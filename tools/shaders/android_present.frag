#version 450
// SPDX-License-Identifier: GPL-2.0-or-later
// Compose the Windows framebuffer and its AND/XOR pointer in the Android
// swapchain attachment. Bytes in the RAM variant are little-endian words.
layout(std430,set=0,binding=0) readonly buffer Layout {
    uint stride, depth;
    int left, top;
    uint width, height;
    uint palette[256];
    int x0, y0, x1, y1;
    uint system[20];
} frame;
layout(std430,set=0,binding=1) readonly buffer Pointer { uint planes[]; } cursor;
#ifdef NEO98_RESIDENT
layout(set=0,binding=3) uniform sampler2D picture;
#else
layout(std430,set=0,binding=2) readonly buffer Screen { uint words[]; } ram;
uint byteAt(uint offset)
{
    return (ram.words[offset >> 2u] >> ((offset & 3u) * 8u)) & 255u;
}
#endif
layout(push_constant) uniform Geometry { uvec2 source, target; } geometry;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;

void main()
{
    // At the native extent this is the exact Windows pixel. Account for
    // any difference in the producer's extent using whole-pixel scaling.
    uvec2 pos = uvec2(gl_FragCoord.xy);
    if (geometry.source != geometry.target)
        pos = pos * geometry.source / geometry.target;
    uvec2 p = pos - uvec2(frame.left, frame.top);
    bool overPointer = p.x < frame.width && p.y < frame.height;
    uint rgb;
#ifdef NEO98_RESIDENT
    vec3 sampleRgb = texelFetch(picture, ivec2(pos), 0).rgb;
    if (frame.depth == 32u && !overPointer) {
        color = vec4(sampleRgb, 1.0);
        return;
    }
    uvec3 c = uvec3(round(sampleRgb * 255.0));
    if (frame.depth == 16u) {
        // Match the RGB555 guest readback and RAM display, then apply the
        // pointer to the expanded channels just as the CPU would.
        c = (c * 31u + 127u) / 255u;
        c = (c * 255u + 15u) / 31u;
    }
    rgb = (c.r << 16u) | (c.g << 8u) | c.b;
#else
    uint offset = pos.y * frame.stride + pos.x * (frame.depth >> 3u);
    if (frame.depth == 32u) {
        // The upload buffer is packed and every 32-bit row is word-aligned.
        rgb = ram.words[offset >> 2u];
    } else if (frame.depth == 8u) {
        uint b = byteAt(offset);
        rgb = frame.palette[b];
        if ((b < 10u || b >= 246u) && frame.x1 > 0 &&
            int(pos.x) >= frame.x0 && int(pos.x) < frame.x1 &&
            int(pos.y) >= frame.y0 && int(pos.y) < frame.y1)
            rgb = frame.system[b < 10u ? b : b - 236u];
    } else if (frame.depth == 16u) {
        uint v = byteAt(offset) | (byteAt(offset + 1u) << 8u);
        uvec3 c = ((uvec3(v >> 10u, v >> 5u, v) & 31u) * 255u + 15u) / 31u;
        rgb = (c.r << 16u) | (c.g << 8u) | c.b;
    } else {
        rgb = byteAt(offset) | (byteAt(offset + 1u) << 8u) | (byteAt(offset + 2u) << 16u);
    }
#endif
    if (overPointer) {
        uint i = p.y * frame.width + p.x;
        rgb = (rgb & cursor.planes[i]) ^ cursor.planes[i + frame.width * frame.height];
    }
    color = vec4(vec3((rgb >> 16u) & 255u, (rgb >> 8u) & 255u, rgb & 255u) / 255.0, 1.0);
}
