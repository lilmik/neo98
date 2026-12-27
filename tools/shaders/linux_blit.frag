// SPDX-License-Identifier: GPL-2.0-or-later
#version 450
layout(set=0, binding=0) uniform sampler2DArray source;
layout(push_constant) uniform Rectangles {
    ivec4 dst;  // origin and extent, in pixels
    ivec4 src;
} rect;
layout(location=0) out vec4 color;
void main()
{
    // Match HalBlt's integer truncation at the top-left of every pixel.
    // Sampling normalized coordinates at pixel centres shifts odd stretches.
    ivec2 offset = ivec2(gl_FragCoord.xy) - rect.dst.xy;
    ivec2 p = rect.src.xy + (offset * rect.src.zw) / rect.dst.zw;
    color = texelFetch(source, ivec3(p, 0), 0);
}
