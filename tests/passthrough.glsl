#version 330 core
#ifdef VERTEX
in vec2 TexCoord;
out vec2 uv;
void main() {
    uv = TexCoord;
    gl_Position = vec4(TexCoord * 2.0 - 1.0, 0.0, 1.0);
}
#endif
#ifdef FRAGMENT
uniform sampler2D Texture;
in vec2 uv;
out vec4 color;
void main() {
    color = texture(Texture, uv);
}
#endif
