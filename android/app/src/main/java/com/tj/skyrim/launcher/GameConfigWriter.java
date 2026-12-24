package com.tj.skyrim.launcher;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Writes everything the runtime reads before the game starts:
 * <ul>
 *   <li>SkyrimPrefs.ini (graphics, from the chosen preset file plus the
 *       individual options),</li>
 *   <li>Skyrim.ini (the game language),</li>
 *   <li>Plugins.txt and loadorder.txt (the Data Files),</li>
 *   <li>display.cfg and touch.cfg,</li>
 *   <li>port/dxvk.conf (the frame rate cap).</li>
 * </ul>
 *
 * <p>When the previous launch's options are known, only the settings that
 * changed are written to the INIs, so edits the player made by hand survive.
 * A new preset or "Reapply preset" writes the whole preset again.
 */
public final class GameConfigWriter {

    /** The INI each preset starts from (index = preset). */
    private static final String[] PRESET_FILES =
            {"low.ini", "low.ini", "medium.ini", "high.ini", "VeryHigh.ini"};
    private static final int[] AA_VALUES = {1, 2, 4, 8};
    private static final int[] ANISO_VALUES = {1, 2, 4, 8, 16};
    private static final int[] TEXQ_SKIP = {2, 1, 0};                 // iTexMipMapSkip
    private static final int[] SHADOW_RESOLUTION = {512, 1024, 2048, 4096};
    /* Shadow resolution keeps the game's preset sizes. The distance is raised
     * above the preset values on purpose: the edge of the shadow map is a
     * hard line that crosses the ground close to the player, so it looks like
     * the shadow moves and changes shape when the camera turns. Pushing the
     * edge further out keeps the visible ground inside the map. Bias and blur
     * come from the game's own presets. The preset INIs are not part of a
     * Data-only install, so these have to be written here. */
    private static final String[] SHADOW_DISTANCE =
            {"4000.0000", "5000.0000", "6000.0000", "8000.0000"};
    private static final String[] SHADOW_BIAS =
            {"0.5000", "0.3000", "0.2500", "0.1500"};
    /* Vanilla shadows are meant to be blurred: 0 shows the raw shadow-map
     * texels and their striping, especially at 512. */
    private static final String[] SHADOW_BLUR = {"3", "3", "3", "3"};
    private static final String INTERIOR_SHADOW_DISTANCE = "3000.0000";
    private static final int[] DECAL_COUNT = {0, 100, 250, 1000};
    private static final String[] FADE_MULT = {"2.5", "4.5", "6.5", "9.0"};
    private static final int[] PARTICLE_COUNT = {0, 100, 250, 500};
    static final String[] LANG_CODES =
            {"ENGLISH", "FRENCH", "GERMAN", "ITALIAN", "SPANISH", "POLISH", "RUSSIAN", "JAPANESE"};

    private final DisplayModes modes;

    public GameConfigWriter(DisplayModes modes) {
        this.modes = modes;
    }

    /** Writes every managed key; used for a fresh game folder. */
    public void write(LaunchPlan plan) throws Exception {
        write(plan, null, false);
    }

    /**
     * @param previous the options the last Play wrote, or null when unknown
     * @param reapplyPreset true for the "Reapply preset" button
     */
    public void write(LaunchPlan plan, LauncherChoices previous, boolean reapplyPreset)
            throws Exception {
        LauncherChoices c = plan.choices;
        File game = new File(plan.folder);
        File save = new File(game, "port/save");
        File iniDir = new File(save, "Documents/My Games/Skyrim");
        iniDir.mkdirs();

        File prefsFile = new File(iniDir, "SkyrimPrefs.ini");
        boolean full = previous == null || reapplyPreset || !prefsFile.isFile()
                || previous.preset != c.preset;
        writePrefs(game, prefsFile, c, full, previous);
        writeLanguageIni(new File(iniDir, "Skyrim.ini"), game, c, full, previous);
        PluginFiles.write(plan.folder, plan.plugins);

        int[] aspect = modes.rawAspect(c.aspect);
        writeLine(new File(save, "display.cfg"), aspect[0] + " " + aspect[1]);
        int fg = c.frameGen == 1 ? 2 : c.frameGen == 2 ? 3 : c.frameGen == 3 ? 4 :
                c.frameGen == 4 ? 5 : 0;
        writeLine(new File(save, "framegen.txt"), Integer.toString(fg));
        String audio = c.audioDriver == 1 ? "openslES" : c.audioDriver == 2 ? "AAudio" : "default";
        writeLine(new File(save, "audio_driver.txt"), audio);
        writeLine(new File(save, "touch.cfg"),
                (c.touchControls ? 1 : 0) + " " + (c.nintendoLayout ? 1 : 0) + " "
                        + c.cameraMode + " " + (c.touchLabels ? 1 : 0) + " "
                        + (c.touchColored ? 1 : 0) + " " + c.cameraSensitivity + " "
                        + (c.touchHotkeys ? 1 : 0) + " " + (c.touchContextual ? 1 : 0));

        new File(save, "nativeui.txt").delete();
        writeSwitch(save, "teofis.txt", c.teofis);
        writeSwitch(save, "noasync.txt", !c.asyncRendering);
        writeSwitch(save, "bilinear.txt", c.bilinear);
        writeSwitch(save, "devicelock.txt", c.deviceLock);
        writeSwitch(save, "skse.txt", c.skseEnable);
        writeSwitch(save, "checkerboard.txt", c.checkerboard);
        writeLine(new File(save, "renderer.txt"), c.renderer == 1 ? "gles" : "dxvk");
        writeCpuCores(save, c.cpuCores);
        writeDxvkConf(new File(game, "port/dxvk.conf"), c);
    }

    /* ------------------------------------------------------------------ */

    /** Keeps what is in the file, starts from the preset's INI, applies the options. */
    private void writePrefs(File game, File out, LauncherChoices c, boolean full,
                            LauncherChoices p) throws Exception {
        boolean size = full || p.width != c.width || p.height != c.height;
        boolean aa = full || p.antialiasing != c.antialiasing;
        boolean aniso = full || p.anisotropy != c.anisotropy;
        boolean texq = full || p.textureQuality != c.textureQuality;
        boolean shadow = full || p.shadowDetail != c.shadowDetail
                || p.disableShadows != c.disableShadows;
        boolean decals = full || p.decals != c.decals;
        boolean blur = full || p.blur != c.blur;
        boolean dof = full || p.depthOfField != c.depthOfField;
        boolean fade = full || p.fade != c.fade;
        boolean fxaa = full || p.fxaa != c.fxaa;
        boolean vsync = full || p.vsync != c.vsync;
        boolean trees = full || p.disableTreeAnimations != c.disableTreeAnimations;
        boolean particles = full || p.particleQuality != c.particleQuality;
        boolean shortDist = full || p.shortDistances != c.shortDistances;
        boolean shortLight = full || p.shortLightFade != c.shortLightFade;
        if (!(size || aa || aniso || texq || shadow || decals || blur || dof || fade
                || fxaa || vsync || trees || particles || shortDist || shortLight)) {
            return;
        }

        IniFile ini = IniFile.load(out);
        if (full) {
            File preset = Fs.findCi(game, PRESET_FILES[c.preset]);
            if (preset != null) ini.merge(preset);
        }

        if (size) {
            ini.put("Display", "iSize W", Integer.toString(c.width));
            ini.put("Display", "iSize H", Integer.toString(c.height));
            ini.put("Display", "bFull Screen", "1");
        }
        if (aa) ini.put("Display", "iMultiSample", Integer.toString(AA_VALUES[c.antialiasing]));
        if (aniso)
            ini.put("Display", "iMaxAnisotropy", Integer.toString(ANISO_VALUES[c.anisotropy]));
        if (texq)
            ini.put("Display", "iTexMipMapSkip", Integer.toString(TEXQ_SKIP[c.textureQuality]));

        boolean extraLow = c.preset == 0;
        if (shadow) {
            int shadows = SHADOW_RESOLUTION[c.shadowDetail];
            boolean shadowsOff = c.disableShadows || extraLow;
            ini.put("Display", "iShadowMapResolution", Integer.toString(shadows));
            ini.put("Display", "iShadowMapResolutionPrimary", Integer.toString(shadows));
            ini.put("Display", "iShadowMapResolutionSecondary",
                    Integer.toString(Math.max(512, shadows / 2)));
            /* Distance, bias and blur belong with the resolution. Without these
             * keys the game falls back to its compiled defaults (a short distance
             * and a high bias), so the shadow-map edge crosses the ground near the
             * player and shadows detach from their casters. */
            ini.put("Display", "fShadowDistance", SHADOW_DISTANCE[c.shadowDetail]);
            ini.put("Display", "fInteriorShadowDistance", INTERIOR_SHADOW_DISTANCE);
            ini.put("Display", "fShadowBiasScale", SHADOW_BIAS[c.shadowDetail]);
            ini.put("Display", "iBlurDeferredShadowMask", SHADOW_BLUR[c.shadowDetail]);
            ini.put("Display", "iShadowFilter", "3");
            ini.put("Display", "iShadowMode", "3");
            ini.put("Display", "iShadowMaskQuarter", "4");
            /* Disabling shadows must turn the passes off too: only shrinking the
             * map leaves the deferred shadow pass running every frame, which made
             * the option slower than shadows on. Keep the preset's valid map
             * size/distances and disable the passes explicitly.
             * Deferred shadows are off: they add a screen-space mask pass and were
             * part of the profile tested on the device. Land and grass shadows
             * depend on that path, so they are off too. */
            ini.put("Display", "bDrawShadows", shadowsOff ? "0" : "1");
            ini.put("Display", "bDeferredShadows", "0");
            ini.put("Display", "bDrawLandShadows", "0");
            ini.put("Display", "bShadowsOnGrass", "0");
            /* Both pre-passes are off by default in the game and are known to
             * cause objects and the shadow mask to flash; do not force them on. */
            ini.put("Display", "bShadowMaskZPrepass", "0");
            ini.put("Display", "bMainZPrepass", "0");
        }

        if (decals) {
            int dec = DECAL_COUNT[c.decals];
            ini.put("Decals", "bDecals", dec > 0 ? "1" : "0");
            ini.put("Decals", "bSkinnedDecals", dec > 0 ? "1" : "0");
            ini.put("Decals", "uMaxDecals", Integer.toString(dec));
            ini.put("Decals", "uMaxSkinDecals", Integer.toString(dec / 10));
            ini.put("Display", "iMaxDecalsPerFrame", Integer.toString(dec / 10));
            ini.put("Display", "iMaxSkinDecalsPerFrame", Integer.toString(dec / 40));
        }

        if (blur) ini.put("Imagespace", "iRadialBlurLevel", Integer.toString(c.blur));
        if (dof)
            ini.put("Imagespace", "bDoDepthOfField", c.depthOfField ? "1" : "0");

        if (fade) {
            if (extraLow) {
                /* The official "Extra low" preset's own fade values. */
                ini.put("LOD", "fLODFadeOutMultObjects", "2.0");
                ini.put("LOD", "fLODFadeOutMultItems", "1.0");
                ini.put("LOD", "fLODFadeOutMultActors", "2.0");
            } else {
                String fm = FADE_MULT[c.fade];
                ini.put("LOD", "fLODFadeOutMultObjects", fm);
                ini.put("LOD", "fLODFadeOutMultItems", fm);
                ini.put("LOD", "fLODFadeOutMultActors", fm);
            }
        }

        if (fxaa) ini.put("Display", "bFXAAEnabled", c.fxaa ? "1" : "0");
        if (vsync) ini.put("Display", "iPresentInterval", c.vsync ? "1" : "0");

        if (full) {
            ini.put("MAIN", "bGamepadEnable", "1");
            ini.put("Controls", "bGamePadRumble", "1");
        }

        if (full && extraLow) {
            /* The official "Extra low" preset's non-row values: grass off,
             * short LODs, 100 particles, cheap water, no skinned trees. The
             * rows above already carry the preset's textures/AA/decals/DOF. */
            ini.put("Display", "fTreesMidLODSwitchDist", "1800.0000");
            ini.put("Display", "fMeshLODLevel2FadeTreeDistance", "1024.0000");
            ini.put("Display", "fMeshLODLevel1FadeTreeDistance", "1422.0000");
            ini.put("Display", "fMeshLODLevel2FadeDist", "1536.0000");
            ini.put("Display", "fMeshLODLevel1FadeDist", "2048.0000");
            ini.put("Display", "fLightLODStartFade", "500.0000");
            ini.put("Display", "fSpecularLODStartFade", "250.0000");
            ini.put("Display", "fDecalLOD1", "500.0000");
            ini.put("Display", "fDecalLOD2", "750.0000");
            ini.put("Display", "fShadowLODStartFade", "100.0000");
            ini.put("TerrainManager", "fTreeLoadDistance", "12000.0000");
            ini.put("TerrainManager", "fBlockMaximumDistance", "50000.0000");
            ini.put("TerrainManager", "fBlockLevel1Distance", "16384.0000");
            ini.put("TerrainManager", "fBlockLevel0Distance", "10240.0000");
            ini.put("TerrainManager", "fSplitDistanceMult", "0.4000");
            ini.put("Particles", "iMaxParticles", "100");
            ini.put("Water", "bUseWaterDisplacements", "0");
            ini.put("Water", "bUseWaterRefractions", "0");
            ini.put("Water", "bUseWaterReflections", "0");
            ini.put("Water", "bUseWaterDepth", "0");
            ini.put("Water", "iWaterReflectHeight", "64");
            ini.put("Water", "iWaterReflectWidth", "64");
        }
        if (trees) {
            if (c.disableTreeAnimations || extraLow) {
                ini.put("Trees", "bRenderSkinnedTrees", "0");
                ini.put("Trees", "uiMaxSkinnedTreesToRender", extraLow ? "20" : "40");
            } else {
                ini.put("Trees", "bRenderSkinnedTrees", "1");
                ini.put("Trees", "uiMaxSkinnedTreesToRender", "40");
            }
        }
        if (particles) {
            int count = PARTICLE_COUNT[Math.max(0, Math.min(3, c.particleQuality))];
            ini.put("Particles", "iMaxParticles", Integer.toString(count));
        }
        if (shortDist && c.shortDistances) {
            ini.put("Display", "fTreesMidLODSwitchDist", "1200.0000");
            ini.put("Display", "fMeshLODLevel2FadeTreeDistance", "512.0000");
            ini.put("Display", "fMeshLODLevel1FadeTreeDistance", "711.0000");
            ini.put("Display", "fMeshLODLevel2FadeDist", "768.0000");
            ini.put("Display", "fMeshLODLevel1FadeDist", "1024.0000");
        }
        if (shortLight && c.shortLightFade) {
            ini.put("Display", "fLightLODStartFade", "300.0000");
            ini.put("Display", "fSpecularLODStartFade", "150.0000");
            ini.put("Display", "fShadowLODStartFade", "75.0000");
            ini.put("Display", "fDecalLOD1", "250.0000");
            ini.put("Display", "fDecalLOD2", "400.0000");
        }

        ini.save(out);
    }

    /** sLanguage lives in Skyrim.ini; the folder's Skyrim_default.ini is the base
     *  when it is there (a game folder copied without it still gets the language). */
    private void writeLanguageIni(File out, File game, LauncherChoices c, boolean full,
                                  LauncherChoices p) throws Exception {
        boolean missing = !out.isFile();
        boolean writeAll = full || missing;
        boolean lang = writeAll || p.language != c.language;
        boolean trees = writeAll || p.disableTreeAnimations != c.disableTreeAnimations;
        boolean grass = writeAll || p.disableGrass != c.disableGrass;
        boolean shortDist = writeAll || p.shortDistances != c.shortDistances;
        if (!(writeAll || lang || trees || grass || shortDist)) return;

        IniFile ini = IniFile.load(out);
        if (missing) ini.merge(Fs.findCi(game, "Skyrim_default.ini"));
        boolean extraLow = c.preset == 0;
        boolean grassOff = extraLow || c.disableGrass;
        if (writeAll) {
            ini.put("General", "sLanguage", LANG_CODES[c.language]);
            /* Grass lives in Skyrim.ini, not SkyrimPrefs.ini. Extra low turns it
             * off; any other preset turns it back on unless Disable grass is on. */
            ini.put("Grass", "bAllowCreateGrass", grassOff ? "0" : "1");
            ini.put("Grass", "bAllowLoadGrass", grassOff ? "0" : "1");
            ini.put("Grass", "bDrawShaderGrass", grassOff ? "0" : "1");
            /* Sun shadows are re-projected on a timer. The default transition is
             * slow enough to look like the whole shadow sliding sideways while
             * walking; make the update immediate and frequent instead. These live
             * in Skyrim.ini [Display], not SkyrimPrefs.ini. */
            ini.put("Display", "fSunShadowUpdateTime", "0.0000");
            ini.put("Display", "fSunUpdateThreshold", "0.1000");
            /* fUpdateBudget lives in Skyrim.ini [Trees]; 1.5 is the game's default. */
            ini.put("Trees", "fUpdateBudget",
                    (extraLow || c.disableTreeAnimations) ? "0.0000" : "1.5000");
        } else {
            if (lang) ini.put("General", "sLanguage", LANG_CODES[c.language]);
            if (trees) {
                ini.put("Trees", "fUpdateBudget",
                        (extraLow || c.disableTreeAnimations) ? "0.0000" : "1.5000");
            }
        }
        if (grass) {
            ini.put("Grass", "bAllowCreateGrass", grassOff ? "0" : "1");
            ini.put("Grass", "bAllowLoadGrass", grassOff ? "0" : "1");
            ini.put("Grass", "bDrawShaderGrass", grassOff ? "0" : "1");
        }
        if (shortDist && c.shortDistances) {
            ini.put("TerrainManager", "fTreeLoadDistance", "6000.0000");
            ini.put("TerrainManager", "fBlockMaximumDistance", "25000.0000");
            ini.put("TerrainManager", "fBlockLevel1Distance", "8192.0000");
            ini.put("TerrainManager", "fBlockLevel0Distance", "5120.0000");
            ini.put("TerrainManager", "fSplitDistanceMult", "0.3000");
        }
        ini.save(out);
    }

    /** The runtime reads a few empty "switch" files next to the saves. */
    private void writeSwitch(File save, String name, boolean on) throws IOException {
        File f = new File(save, name);
        if (on && !f.isFile()) new FileOutputStream(f).close();
        if (!on && f.isFile()) f.delete();
    }

    private void writeCpuCores(File save, int mode) throws IOException {
        writeSwitch(save, "singlecore.txt", mode == 3);
        writeSwitch(save, "allcores.txt", mode == 1);
        writeSwitch(save, "fastcores.txt", mode == 2);
    }

    /** Only the keys the launcher manages are rewritten; everything the user
     * put in dxvk.conf is left alone. Float emulation is on (prevents NaNs in
     * the HDR/blur passes), the DXVK state cache stays off (rebuilding it at
     * startup costs CPU), the present interval follows vertical sync, async
     * shader compilation follows the launcher option, and the frame cap is
     * always written. */
    private void writeDxvkConf(File out, LauncherChoices c) throws IOException {
        LinkedHashMap<String, String> managed = new LinkedHashMap<>();
        /* Always managed: a stale "maxFrameRate = 30" left in the file by an
         * older launcher combined with vsync made the frame limiter wait on
         * top of vblank (12 fps instead of 60). Writing 0 disables the cap. */
        managed.put("d3d9.maxFrameRate", c.frameCap > 0 ? Integer.toString(c.frameCap) : "0");
        managed.put("d3d9.presentInterval", c.vsync ? "1" : "0");
        managed.put("d3d9.floatEmulation", "True");
        managed.put("dxvk.enableAsync", c.asyncRendering ? "True" : "False");
        managed.put("dxvk.enableStateCache", "False");

        List<String> lines = new ArrayList<>();
        if (out.isFile()) {
            for (String s : Fs.readText(out).split("\n", -1)) {
                String t = s.trim();
                int eq = t.indexOf('=');
                String key = eq > 0 ? t.substring(0, eq).trim() : "";
                if (managed.containsKey(key)) continue;
                lines.add(s);
            }
        }
        while (!lines.isEmpty() && lines.get(lines.size() - 1).trim().isEmpty())
            lines.remove(lines.size() - 1);
        for (Map.Entry<String, String> e : managed.entrySet())
            lines.add(e.getKey() + " = " + e.getValue());
        StringBuilder sb = new StringBuilder();
        for (String s : lines) sb.append(s).append('\n');
        writeRaw(out, sb.toString());
    }

    private static void writeLine(File f, String line) throws IOException {
        writeRaw(f, line + "\n");
    }

    private static void writeRaw(File f, String content) throws IOException {
        try (Writer w = new OutputStreamWriter(new FileOutputStream(f))) {
            w.write(content);
        }
    }
}
