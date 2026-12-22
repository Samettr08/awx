#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "../include/awx_common.h"

int main() {
    // 1. Defaults
    AwxConfig cfg{};
    awx_config_set_defaults(&cfg);
    assert(cfg.glass_mode == AWX_GLASS_LIQUID);
    assert(cfg.mod_liquid_glass == 1);
    assert(cfg.mod_frosted_taskbar == 1);
    assert(cfg.mod_dynamic_island == 1);
    assert(cfg.taskbar_alpha == 215);
    assert(cfg.island_width == 300);

    // 2. Round-trip serialize / parse
    cfg.glass_mode = AWX_GLASS_FROSTED;
    cfg.mod_floating_taskbar = 1;
    cfg.mod_compact_taskbar = 1;
    cfg.mod_dynamic_island = 0;
    cfg.taskbar_alpha = 180;
    cfg.copy_to_system32 = 1;

    std::string serialized = awx_config_serialize(&cfg);
    AwxConfig parsed{};
    awx_config_set_defaults(&parsed);
    awx_config_parse_string(serialized.c_str(), &parsed);

    assert(parsed.glass_mode == AWX_GLASS_FROSTED);
    assert(parsed.mod_floating_taskbar == 1);
    assert(parsed.mod_compact_taskbar == 1);
    assert(parsed.mod_dynamic_island == 0);
    assert(parsed.taskbar_alpha == 180);
    assert(parsed.copy_to_system32 == 1);

    // 3. Corrupt / garbage input falls back safely without crashing
    AwxConfig corrupt{};
    awx_config_set_defaults(&corrupt);
    awx_config_parse_string("garbage===@@@\n[broken\ntaskbar_alpha=99999\nglass_mode=-5\n", &corrupt);
    assert(corrupt.taskbar_alpha == 255); // clamped
    assert(corrupt.glass_mode == AWX_GLASS_OFF); // clamped

    std::puts("test_config: ALL PASSED");
    return 0;
}
