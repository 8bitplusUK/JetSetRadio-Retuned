#version 450
// Per-pixel translucency resolve (dreamcomp, engine/docs/runtime-render.md "Per-pixel translucent sort").
//
// The PowerVR sorts translucent polygons per pixel when a game asks for auto-sort. The geometry
// pass (geometry.frag built with -DOIT) appended every translucent fragment to its pixel's list;
// here each list is read back, fragments behind the opaque surface are dropped (the depth test
// the geometry pass could not do: it writes its depth as a logarithm in the fragment shader, which
// rules out the early depth test), the rest are sorted back to front, and each is blended onto the
// opaque colour with its own source and destination instructions, as the hardware's blender would.
// Ties keep the order the game submitted them in.
layout(set = 0, binding = 0) uniform sampler2D opaque_colour;  // the target after the opaque pass
layout(set = 0, binding = 1) uniform sampler2D opaque_depth;   // its depth, as geometry.frag wrote it
layout(set = 0, binding = 2, r32ui) uniform readonly uimage2D heads;
layout(set = 0, binding = 3, std430) readonly buffer Nodes {
    uint count;
    uint capacity;
    uint pad0, pad1;
    uvec4 nodes[];  // x colour (RGBA8), y 1/w (float bits), z blend instructions, w next node
};

layout(location = 0) out vec4 o_colour;

// Enough for the deepest stacks seen (Jet Set Radio's characters: body, outline hull, effects);
// beyond it the farthest fragments are the ones left out.
const int kMax = 32;
const uint kEnd = 0xFFFFFFFFu;

// The same mapping geometry.frag writes, so the comparison is the one the depth test makes.
float depth_of(float inv_w) {
    const float w = 100000.0 * inv_w;
    return log2(1.0 + max(w, -0.999999)) / 34.0;
}

// The hardware's eight blend factors. 2 and 3 are "the other colour": the destination for a
// source factor, the source for a destination factor (renderer.cpp src_factor / dst_factor).
vec4 factor(uint instr, vec4 src, vec4 dst, bool source_side) {
    const vec4 other = source_side ? dst : src;
    switch (instr) {
        case 0u: return vec4(0.0);
        case 1u: return vec4(1.0);
        case 2u: return other;
        case 3u: return vec4(1.0) - other;
        case 4u: return vec4(src.a);
        case 5u: return vec4(1.0 - src.a);
        case 6u: return vec4(dst.a);
        default: return vec4(1.0 - dst.a);
    }
}

void main() {
    const ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 dst = texelFetch(opaque_colour, p, 0);
    // A small allowance under GREATER_EQUAL: the two shaders compute the same logarithm, but not
    // necessarily to the last bit, and a layer drawn exactly on an opaque surface must stay.
    const float floor_depth = texelFetch(opaque_depth, p, 0).r - 1.0e-6;

    float z[kMax];
    uint id[kMax];
    uint colour[kMax];
    uint blend[kMax];
    int n = 0;
    uint node = imageLoad(heads, p).r;
    // The list runs newest first. `guard` bounds the walk even if a node were overwritten.
    for (int guard = 0; node != kEnd && node < capacity && guard < 4096; ++guard) {
        const uvec4 f = nodes[node];
        const float fz = uintBitsToFloat(f.y);
        if (depth_of(fz) >= floor_depth) {
            int slot = n;
            if (n == kMax) {
                // Full: replace the farthest kept fragment if this one is nearer.
                slot = 0;
                for (int i = 1; i < kMax; ++i)
                    if (z[i] < z[slot])
                        slot = i;
                if (fz <= z[slot])
                    slot = -1;
            } else {
                ++n;
            }
            if (slot >= 0) {
                z[slot] = fz;
                id[slot] = node;
                colour[slot] = f.x;
                blend[slot] = f.z;
            }
        }
        node = f.w;
    }

    // Back to front: smallest 1/w (farthest) first; equal depths in submission order (the draw's
    // sequence number in the blend word's upper bits, then the node id within one draw).
    for (int i = 1; i < n; ++i) {
        const float kz = z[i];
        const uint kid = id[i], kc = colour[i], kb = blend[i];
        int j = i - 1;
        // Counted, and the end of the list tested on its own: as one `while` condition, Mesa's software renderer
        // (llvmpipe) never left this loop.
        for (int step = 0; step < kMax; ++step) {
            if (j < 0)
                break;
            if (!(z[j] > kz || (z[j] == kz && ((blend[j] >> 6) > (kb >> 6) ||
                                               ((blend[j] >> 6) == (kb >> 6) && id[j] > kid)))))
                break;
            z[j + 1] = z[j];
            id[j + 1] = id[j];
            colour[j + 1] = colour[j];
            blend[j + 1] = blend[j];
            --j;
        }
        z[j + 1] = kz;
        id[j + 1] = kid;
        colour[j + 1] = kc;
        blend[j + 1] = kb;
    }

    for (int i = 0; i < n; ++i) {
        const vec4 src = unpackUnorm4x8(colour[i]);
        const vec4 sf = factor(blend[i] & 7u, src, dst, true);
        const vec4 df = factor((blend[i] >> 3) & 7u, src, dst, false);
        // The target is 8 bits per channel: each blend lands there before the next reads it.
        dst = round(clamp(src * sf + dst * df, 0.0, 1.0) * 255.0) / 255.0;
    }
    o_colour = dst;
}
