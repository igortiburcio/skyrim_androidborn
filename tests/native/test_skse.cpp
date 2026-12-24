#include "harness.h"
#include "skse_pe.h"

namespace {

void fake_pe(uint8_t *buf, size_t n, uint16_t machine) {
    memset(buf, 0, n);
    buf[0] = 'M'; buf[1] = 'Z';
    uint32_t pe = 0x80;
    buf[0x3C] = (uint8_t)pe;
    buf[pe] = 'P'; buf[pe + 1] = 'E';
    buf[pe + 4] = (uint8_t)(machine & 0xFF);
    buf[pe + 5] = (uint8_t)(machine >> 8);
}

TEST(classifies_x86_and_x64_pe_headers) {
    uint8_t b[256];
    fake_pe(b, sizeof b, 0x014C);
    CHECK_INT(skse_pe_machine(b, sizeof b), SKSE_PE_X86_32);
    fake_pe(b, sizeof b, 0x8664);
    CHECK_INT(skse_pe_machine(b, sizeof b), SKSE_PE_X86_64);
}

TEST(damaged_or_short_headers_are_unknown) {
    uint8_t b[256];
    memset(b, 0, sizeof b);
    CHECK_INT(skse_pe_machine(b, sizeof b), SKSE_PE_UNKNOWN);
    CHECK_INT(skse_pe_machine(nullptr, 0), SKSE_PE_UNKNOWN);
    b[0] = 'M'; b[1] = 'Z'; b[0x3C] = (uint8_t)0xF0;
    CHECK_INT(skse_pe_machine(b, 0x40), SKSE_PE_UNKNOWN);
}

} // namespace

int main() {
    RUN(classifies_x86_and_x64_pe_headers);
    RUN(damaged_or_short_headers_are_unknown);
    return th_report("skse_pe");
}
