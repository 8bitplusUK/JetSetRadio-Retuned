#version 450
// Per-pixel translucency resolve (dreamcomp): one triangle that covers the whole target. The
// fragment shader reads everything by pixel coordinate, so no attributes are needed.
void main() {
    const vec2 uv = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
