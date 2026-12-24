package com.tj.skyrim.launcher;

/**
 * The options the user picked, frozen as they will be written to the game's
 * files. Indexes mean the same as in the option rows; the resolution is the
 * concrete mode (width x height), not the row index.
 */
public final class LauncherChoices {

    final int preset;          /* Detail: 0 Extra low .. 4 Ultra */
    final int aspect;          /* DisplayModes.ASPECTS index */
    final int width, height;   /* the selected display mode */
    final int antialiasing;    /* x1 x2 x4 x8 */
    final int anisotropy;      /* x1 x2 x4 x8 x16 */
    final int textureQuality;  /* Low Medium High */
    final int shadowDetail;    /* Low Medium High Ultra */
    final int decals;          /* None Low Medium High */
    final int blur;            /* radial blur level 0..2 */
    final int fade;            /* object fade 0..3 */
    final int frameCap;        /* 0 = off, else 30/60/120 fps */
    final int language;        /* index into the language list */

    final boolean fxaa;
    final boolean vsync;
    final boolean depthOfField;
    final boolean disableShadows;
    final boolean teofis;             /* disable end-of-frame post-processing */
    final boolean disableTreeAnimations;
    final boolean asyncRendering;     /* compile shaders on background threads */
    final boolean sustainedPerformance;
    final boolean showFps;
    final boolean touchControls;
    final boolean nintendoLayout;
    final int cameraMode;        /* 0 = fixed stick, 1 = touch drag */
    final int cpuCores;          /* 0 auto, 1 all, 2 fast only, 3 one fast core */

    final boolean fpsFull;           /* FPS counter shows CPU/GPU/RAM too */
    final boolean touchLabels;       /* draw button names on the touch overlay */
    final boolean touchColored;      /* Xbox colours instead of white buttons */
    final int cameraSensitivity;     /* 0 low, 1 normal, 2 high */
    final boolean disableGrass;
    final int particleQuality;       /* 0 off, 1 low, 2 medium, 3 high */
    final boolean shortDistances;    /* shorter terrain and tree distance */
    final boolean shortLightFade;    /* shorter light and shine distance */
    final boolean bilinear;          /* bilinear texture filtering */
    final boolean deviceLock;        /* put the D3D9 multithread lock back */
    final int audioDriver;           /* 0 default, 1 OpenSL ES, 2 AAudio */
    final boolean skseEnable;        /* experimental SKSE plugin loading */
    final boolean touchHotkeys;      /* show touch hotkey buttons 1-8 */
    final int frameGen;              /* 0 off, 1 2x, 2 3x crossfade, 3/4 MCI */
    final boolean touchContextual;   /* hide A/RB when the HUD has nothing for them */
    final boolean checkerboard;      /* per-line checkerboard reconstruction pass */
    final int renderer;              /* 0 DXVK/Vulkan, 1 OpenGL ES 3 probe */

    LauncherChoices(int preset, int aspect, int width, int height,
                    int antialiasing, int anisotropy, int textureQuality, int shadowDetail,
                    int decals, int blur, int fade, int frameCap, int language,
                    boolean fxaa, boolean vsync, boolean depthOfField, boolean disableShadows,
                    boolean teofis, boolean disableTreeAnimations, boolean asyncRendering,
                    boolean sustainedPerformance,
                    boolean showFps, boolean touchControls, boolean nintendoLayout,
                    int cameraMode) {
        this(preset, aspect, width, height, antialiasing, anisotropy, textureQuality,
                shadowDetail, decals, blur, fade, frameCap, language, fxaa, vsync,
                depthOfField, disableShadows, teofis, disableTreeAnimations,
                asyncRendering, sustainedPerformance, showFps, touchControls,
                nintendoLayout, cameraMode, 0, false, true, true, 1, false, 1,
                false, false, false, false, 0, false, false, 0, false, false, 0);
    }

    LauncherChoices(int preset, int aspect, int width, int height,
                    int antialiasing, int anisotropy, int textureQuality, int shadowDetail,
                    int decals, int blur, int fade, int frameCap, int language,
                    boolean fxaa, boolean vsync, boolean depthOfField, boolean disableShadows,
                    boolean teofis, boolean disableTreeAnimations, boolean asyncRendering,
                    boolean sustainedPerformance,
                    boolean showFps, boolean touchControls, boolean nintendoLayout,
                    int cameraMode, int cpuCores) {
        this(preset, aspect, width, height, antialiasing, anisotropy, textureQuality,
                shadowDetail, decals, blur, fade, frameCap, language, fxaa, vsync,
                depthOfField, disableShadows, teofis, disableTreeAnimations,
                asyncRendering, sustainedPerformance, showFps, touchControls,
                nintendoLayout, cameraMode, cpuCores, false, true, true, 1, false, 1,
                false, false, false, false, 0, false, false, 0, false, false, 0);
    }

    LauncherChoices(int preset, int aspect, int width, int height,
                    int antialiasing, int anisotropy, int textureQuality, int shadowDetail,
                    int decals, int blur, int fade, int frameCap, int language,
                    boolean fxaa, boolean vsync, boolean depthOfField, boolean disableShadows,
                    boolean teofis, boolean disableTreeAnimations, boolean asyncRendering,
                    boolean sustainedPerformance,
                    boolean showFps, boolean touchControls, boolean nintendoLayout,
                    int cameraMode, int cpuCores,
                    boolean fpsFull, boolean touchLabels, boolean touchColored,
                    int cameraSensitivity, boolean disableGrass, int particleQuality,
                    boolean shortDistances, boolean shortLightFade, boolean bilinear,
                    boolean deviceLock, int audioDriver, boolean skseEnable,
                    boolean touchHotkeys, int frameGen, boolean touchContextual,
                    boolean checkerboard, int renderer) {
        this.preset = preset;
        this.aspect = aspect;
        this.width = width;
        this.height = height;
        this.antialiasing = antialiasing;
        this.anisotropy = anisotropy;
        this.textureQuality = textureQuality;
        this.shadowDetail = shadowDetail;
        this.decals = decals;
        this.blur = blur;
        this.fade = fade;
        this.frameCap = frameCap;
        this.language = language;
        this.fxaa = fxaa;
        this.vsync = vsync;
        this.depthOfField = depthOfField;
        this.disableShadows = disableShadows;
        this.teofis = teofis;
        this.disableTreeAnimations = disableTreeAnimations;
        this.asyncRendering = asyncRendering;
        this.sustainedPerformance = sustainedPerformance;
        this.showFps = showFps;
        this.touchControls = touchControls;
        this.nintendoLayout = nintendoLayout;
        this.cameraMode = cameraMode;
        this.cpuCores = cpuCores;
        this.fpsFull = fpsFull;
        this.touchLabels = touchLabels;
        this.touchColored = touchColored;
        this.cameraSensitivity = cameraSensitivity;
        this.disableGrass = disableGrass;
        this.particleQuality = particleQuality;
        this.shortDistances = shortDistances;
        this.shortLightFade = shortLightFade;
        this.bilinear = bilinear;
        this.deviceLock = deviceLock;
        this.audioDriver = audioDriver;
        this.skseEnable = skseEnable;
        this.touchHotkeys = touchHotkeys;
        this.frameGen = frameGen;
        this.touchContextual = touchContextual;
        this.checkerboard = checkerboard;
        this.renderer = renderer;
    }

    /** One line recording the options last written to the game files. */
    public String encode() {
        StringBuilder sb = new StringBuilder();
        int[] ints = {preset, aspect, width, height, antialiasing, anisotropy,
                textureQuality, shadowDetail, decals, blur, fade, frameCap, language};
        for (int v : ints) sb.append(v).append(' ');
        boolean[] bools = {fxaa, vsync, depthOfField, disableShadows, teofis,
                disableTreeAnimations, asyncRendering, sustainedPerformance, showFps,
                touchControls, nintendoLayout};
        for (boolean b : bools) sb.append(b ? 1 : 0).append(' ');
        sb.append(cameraMode).append(' ').append(cpuCores).append(' ')
                .append(fpsFull ? 1 : 0).append(' ')
                .append(touchLabels ? 1 : 0).append(' ')
                .append(touchColored ? 1 : 0).append(' ').append(cameraSensitivity).append(' ')
                .append(disableGrass ? 1 : 0).append(' ').append(particleQuality).append(' ')
                .append(shortDistances ? 1 : 0).append(' ')
                .append(shortLightFade ? 1 : 0).append(' ')
                .append(bilinear ? 1 : 0).append(' ')
                .append(deviceLock ? 1 : 0).append(' ').append(audioDriver)
                .append(' ').append(skseEnable ? 1 : 0)
                .append(' ').append(touchHotkeys ? 1 : 0)
                .append(' ').append(frameGen)
                .append(' ').append(touchContextual ? 1 : 0)
                .append(' ').append(checkerboard ? 1 : 0).append(' ').append(renderer);
        return sb.toString();
    }

    /** The options from {@link #encode()}, or null when missing or damaged. */
    public static LauncherChoices decode(String text) {
        if (text == null || text.trim().isEmpty()) return null;
        String[] f = text.trim().split("\\s+");
        if (f.length != 43) return null;
        try {
            int i = 0;
            int preset = Integer.parseInt(f[i++]);
            int aspect = Integer.parseInt(f[i++]);
            int width = Integer.parseInt(f[i++]);
            int height = Integer.parseInt(f[i++]);
            int aa = Integer.parseInt(f[i++]);
            int aniso = Integer.parseInt(f[i++]);
            int texq = Integer.parseInt(f[i++]);
            int shadow = Integer.parseInt(f[i++]);
            int decals = Integer.parseInt(f[i++]);
            int blur = Integer.parseInt(f[i++]);
            int fade = Integer.parseInt(f[i++]);
            int frameCap = Integer.parseInt(f[i++]);
            int language = Integer.parseInt(f[i++]);
            boolean fxaa = Integer.parseInt(f[i++]) != 0;
            boolean vsync = Integer.parseInt(f[i++]) != 0;
            boolean dof = Integer.parseInt(f[i++]) != 0;
            boolean noShadows = Integer.parseInt(f[i++]) != 0;
            boolean teofis = Integer.parseInt(f[i++]) != 0;
            boolean noTrees = Integer.parseInt(f[i++]) != 0;
            boolean async = Integer.parseInt(f[i++]) != 0;
            boolean sustained = Integer.parseInt(f[i++]) != 0;
            boolean fps = Integer.parseInt(f[i++]) != 0;
            boolean touch = Integer.parseInt(f[i++]) != 0;
            boolean nintendo = Integer.parseInt(f[i++]) != 0;
            int camera = Integer.parseInt(f[i++]);
            int cpu = Integer.parseInt(f[i++]);
            boolean fpsFull = Integer.parseInt(f[i++]) != 0;
            boolean touchLabels = Integer.parseInt(f[i++]) != 0;
            boolean touchColored = Integer.parseInt(f[i++]) != 0;
            int cameraSens = Integer.parseInt(f[i++]);
            boolean disableGrass = Integer.parseInt(f[i++]) != 0;
            int particles = Integer.parseInt(f[i++]);
            boolean shortDistances = Integer.parseInt(f[i++]) != 0;
            boolean shortLight = Integer.parseInt(f[i++]) != 0;
            boolean bilinear = Integer.parseInt(f[i++]) != 0;
            boolean deviceLock = Integer.parseInt(f[i++]) != 0;
            int audioDriver = Integer.parseInt(f[i++]);
            boolean skseEnable = Integer.parseInt(f[i++]) != 0;
            boolean touchHotkeys = Integer.parseInt(f[i++]) != 0;
            int frameGen = Integer.parseInt(f[i++]);
            boolean touchContextual = Integer.parseInt(f[i++]) != 0;
            boolean checkerboard = Integer.parseInt(f[i++]) != 0;
            int renderer = Integer.parseInt(f[i]);
            return new LauncherChoices(preset, aspect, width, height, aa, aniso, texq,
                    shadow, decals, blur, fade, frameCap, language, fxaa, vsync, dof,
                    noShadows, teofis, noTrees, async, sustained, fps, touch, nintendo,
                    camera, cpu, fpsFull, touchLabels, touchColored, cameraSens,
                    disableGrass, particles, shortDistances, shortLight, bilinear,
                    deviceLock, audioDriver, skseEnable, touchHotkeys, frameGen,
                    touchContextual, checkerboard, renderer);
        } catch (NumberFormatException e) {
            return null;
        }
    }
}
