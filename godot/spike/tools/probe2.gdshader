shader_type canvas_item;
// Measures the write path (mode 0), the sampler path for an RGBA8 texture
// (mode 1) and for an RGBAF texture (mode 2), over all 256 values at once.
uniform sampler2D state8 : filter_nearest;
uniform sampler2D statef : filter_nearest;
uniform int mode = 0;

void fragment() {
	vec2 px = floor(UV * vec2(256.0, 256.0));
	vec2 uv = (px + vec2(0.5)) / vec2(256.0, 256.0);
	if (mode == 0) {
		COLOR = vec4(px.x / 255.0, px.y / 255.0, 0.5, 1.0);
	} else if (mode == 1) {
		COLOR = texture(state8, uv);
	} else if (mode == 2) {
		COLOR = texture(statef, uv);
	} else {
		COLOR = vec4(px.x / 255.0, px.y / 255.0, 0.5, 1.0) * 0.5;
	}
}
