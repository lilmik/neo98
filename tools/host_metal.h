// SPDX-License-Identifier: GPL-2.0-or-later
// The Metal rasterizer behind the Direct3D HAL and the OpenGL driver of the
// display driver, the host half of src/gpu_backend.h. Install answers the one
// backend of the process, or null on a machine without a Metal device; the
// runners hand it to X86::Application::SetGpuBackend.
#pragma once
#if defined(NEO98_MOBILE) && defined(__OBJC__)
@protocol MTLCommandQueue, MTLCommandBuffer, MTLTexture;
#endif
namespace Gpu { class Backend; }
namespace HostMetal
{
Gpu::Backend *Install();
#ifdef NEO98_MOBILE
// Drain the last presentation and drop views of the retiring guest arena.
void EndSession();
#endif
#if defined(NEO98_MOBILE) && defined(__OBJC__)
// Issue the display pass in the same queue as Direct3D and OpenGL. Reading
// the texture here must neither download it nor mark guest RAM up to date.
id<MTLCommandQueue> DisplayQueue();
id<MTLTexture> DisplayTexture(const unsigned char *bits, int width, int height, unsigned long long &revision);
void SubmitDisplay(id<MTLCommandBuffer> command);
#endif
// Borrow completed BGRA rows until the next GPU or guest operation. The
// caller must fall back to Sync for snapshots, CPU access and mismatches.
const unsigned char *ScanoutPixels(const unsigned char *bits, int width, int height);
// With a Metal-aligned row stride. On the iOS simulator, transfer directly
// into the locked presentation buffer when shared linear views are absent.
const unsigned char *ScanoutRows(const unsigned char *bits, int width, int height, int &bytesPerRow,
                                 unsigned char *output, int outputPitch);
// Number of physical render passes, for batching regressions and diagnostics.
unsigned long long RenderPasses();
void LogStatistics(); // NEO98_METAL_STATS; also usable before the host's _exit.
// Translates a pixel shader and compiles it with the backend's shader source,
// as a draw would; false with the reason for either step. For
// tools/test_d3d_shader_msl.cpp.
bool CompilePixelShader(const unsigned *tokens, unsigned count, char *error, unsigned error_size);
// The same for a vertex shader.
bool CompileVertexShader(const unsigned *tokens, unsigned count, char *error, unsigned error_size);
}
