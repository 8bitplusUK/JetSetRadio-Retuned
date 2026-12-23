#version 450
// The guest's own framebuffer, decoded to RGBA and uploaded. Whatever put the pixels there, a
// render or a direct write by the title, they arrive here the same way.
//
// When the image is larger than the area it is drawn into -- which is every run with --scale above
// 1 -- each output pixel covers several source pixels, and this averages all of them. Picking one
// and discarding the rest is what a plain nearest-neighbour sampler does, and it throws away the
// entire point of drawing at a higher resolution: supersampling only becomes anti-aliasing at the
// moment the extra samples are averaged. Sparse sampling of a detailed image is also what makes
// fine detail crawl and sparkle while the camera moves.
//
// Magnification is left alone: `taps` falls to 1 and the sampler's own filter decides, so the
// guest's pixels are still shown as pixels unless Presenter::smooth asks otherwise.
layout(set = 0, binding = 0) uniform sampler2D image;

layout(push_constant) uniform Push {
    vec2 scale;
    vec2 offset;
    vec2 texel;  // one source texel in texture coordinates
    vec2 taps;   // source texels covered per output pixel, per axis; 1 when magnifying
    vec2 mode;   // x: 1 keeps the texture's (premultiplied) alpha -- an overlay layer (dreamcomp)
                 // y: 1 smooths edges (dreamcomp), where the picture is not averaged anyway
} push;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 colour;

// Four per axis is sixteen samples, which covers --scale 4 into any window big enough to be worth
// looking at. Beyond that the extra taps buy less than they cost.
const int kMaxTaps = 4;

// Edge smoothing (dreamcomp), in the way of FXAA: where the brightness around a pixel jumps, blend
// along the edge. It works on the picture's own pixels, before they are enlarged to the window.
float brightness(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

vec3 pixel(ivec2 p) {
    return texelFetch(image, clamp(p, ivec2(0), textureSize(image, 0) - 1), 0).rgb;
}

// Between pixels, whatever filter the sampler has. `p` is in pixels.
vec3 between(vec2 p) {
    const vec2 q = p - 0.5;
    const ivec2 i = ivec2(floor(q));
    const vec2 f = q - vec2(i);
    return mix(mix(pixel(i), pixel(i + ivec2(1, 0)), f.x),
               mix(pixel(i + ivec2(0, 1)), pixel(i + ivec2(1, 1)), f.x), f.y);
}

vec3 smooth_edges(ivec2 p) {
    const vec3 here = pixel(p);
    const vec2 c = vec2(p) + 0.5;
    const float m = brightness(here);
    const float nw = brightness(between(c + vec2(-0.5, -0.5)));
    const float ne = brightness(between(c + vec2(0.5, -0.5)));
    const float sw = brightness(between(c + vec2(-0.5, 0.5)));
    const float se = brightness(between(c + vec2(0.5, 0.5)));
    const float lo = min(m, min(min(nw, ne), min(sw, se)));
    const float hi = max(m, max(max(nw, ne), max(sw, se)));
    if (hi - lo < max(0.04, hi * 0.1))
        return here;
    // Along the edge: across the direction in which the brightness changes.
    vec2 dir = vec2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    const float small = max((nw + ne + sw + se) * 0.03125, 0.0078125);
    dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + small), vec2(-8.0), vec2(8.0));
    const vec3 near = 0.5 * (between(c - dir / 6.0) + between(c + dir / 6.0));
    const vec3 far = 0.5 * near + 0.25 * (between(c - dir * 0.5) + between(c + dir * 0.5));
    const float b = brightness(far);
    return b < lo || b > hi ? near : far;  // reached past the edge: the short way only
}

void main() {
    // The covering triangle reaches past the image once it is letterboxed or pillarboxed: nothing
    // outside the image is drawn, so the bars keep the clear colour (dreamcomp; this used to smear
    // the image's last row and column across them).
    if (any(lessThan(v_uv, vec2(0.0))) || any(greaterThan(v_uv, vec2(1.0))))
        discard;
    // Rounded up, not truncated. A footprint of 2.67 texels wants three taps; taking two leaves a
    // third of it unsampled, which is the aliasing this exists to remove. The small bias keeps a
    // 1:1 image on the single-tap path, where any averaging would only blur it -- without it a
    // footprint of 1.33, which is what --scale 2 produces in a 960x720 window, would round down to
    // one tap and get nothing.
    const ivec2 n = ivec2(clamp(ceil(push.taps - 0.05), vec2(1.0), vec2(float(kMaxTaps))));
    if (n.x == 1 && n.y == 1) {
        if (push.mode.y > 0.5) {
            colour = vec4(smooth_edges(ivec2(v_uv * vec2(textureSize(image, 0)))), 1.0);
            return;
        }
        const vec4 t = texture(image, v_uv);
        colour = push.mode.x > 0.5 ? t : vec4(t.rgb, 1.0);
        return;
    }
    // Taps are spread one source texel apart and centred on the output pixel, so the footprint is
    // the region that pixel actually covers rather than something offset to one side of it.
    const vec2 first = v_uv - 0.5 * (vec2(n) - 1.0) * push.texel;
    vec4 sum = vec4(0.0);
    for (int y = 0; y < n.y; ++y)
        for (int x = 0; x < n.x; ++x)
            sum += texture(image, first + vec2(float(x), float(y)) * push.texel);
    sum /= float(n.x * n.y);
    colour = push.mode.x > 0.5 ? sum : vec4(sum.rgb, 1.0);
}
