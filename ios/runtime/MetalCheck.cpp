// SPDX-License-Identifier: GPL-2.0-or-later
#include "Mobile.h"
#ifdef NEO98_DEVICE_TESTING
#include "gpu_backend.h"
#include "host_metal.h"
#include <cstdio>
#include <cstring>

int check_metal_passes(int, char **);
int check_d3d_color_mask_metal(int, char **);
int check_d3d_alpha_test_metal(int, char **);
int check_d3d_shader_msl();
int check_mipmap_metal();
int check_d3d_compressed_cube_metal();

int neo98_metal_check(const char *name, const char *log_path)
{
    if (!std::freopen(log_path, "w", stdout)) return 1;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    auto *gpu = HostMetal::Install();
    if (!gpu) { std::puts("CHECK result=1 no_backend"); return 1; }
    std::printf("CHECK device=%s\n", gpu->Name());
    std::printf("CHECK tnl=%d dx8=%d dx9=%d vs=%d ps=%d signed=%d dxt=%d glide=%d\n",
                gpu->TransformAndLight(), gpu->DriverModel8(), gpu->DriverModel9(),
                gpu->VertexShaders(), gpu->PixelShaders(), gpu->SignedByteTextures(),
                gpu->CompressedTextures(), gpu->Glide());
    char command[] = "metal", merged[] = "merged", sweep[] = "--packed-sweep";
    char *args[] = {command, merged, nullptr};
    int result = 1;
    if (!std::strcmp(name, "passes")) result = check_metal_passes(2, args);
    else if (!std::strcmp(name, "color")) result = check_d3d_color_mask_metal(1, args);
    else if (!std::strcmp(name, "alpha")) result = check_d3d_alpha_test_metal(1, args);
    else if (!std::strcmp(name, "packed")) {
        args[1] = sweep;
        result = check_d3d_alpha_test_metal(2, args);
    }
    else if (!std::strcmp(name, "shaders")) result = check_d3d_shader_msl();
    else if (!std::strcmp(name, "mips")) result = check_mipmap_metal();
    else if (!std::strcmp(name, "cube"))
        result = gpu->CompressedTextures() ? check_d3d_compressed_cube_metal() : 77;
    std::printf("CHECK result=%d\n", result);
    return result;
}
#endif
