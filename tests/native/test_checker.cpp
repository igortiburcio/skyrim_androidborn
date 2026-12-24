#include "harness.h"
#include "checker.h"
#include <cstring>

TEST(even_rows_untouched_and_odd_rows_blend_neighbours) {
    uint8_t buf[4][16];
    memset(buf, 0, sizeof buf);
    for (int i = 0; i < 16; i++) { buf[0][i] = 10; buf[2][i] = 30; }
    checker::reconstruct_row(buf[1], buf[0], buf[2], 4, 4, 16);
    for (int i = 0; i < 16; i++) CHECK_INT(buf[1][i], 20);
    CHECK(checker::is_odd_row(1));
    CHECK(!checker::is_odd_row(2));
}

int main() {
    RUN(even_rows_untouched_and_odd_rows_blend_neighbours);
    return th_report("checker");
}
