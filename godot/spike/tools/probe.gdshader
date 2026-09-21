shader_type canvas_item;
// Probe: answers "what does a canvas_item shader actually see and write"
// before any damage code is written.
//
// mode 0: echo texel x of the state texture (61 x 1, RGBA8) unchanged.
// mode 1: a constant half-grey.
// mode 2: transparent.
// mode 3: the state texel times 0.5, to check whether the write is linear.
uniform sampler2D state_tex : filter_nearest;
uniform int mode = 0;

void fragment() {
	vec2 px = floor(UV * vec2(76.0, 156.0));
	float idx = mod(px.x, 61.0);
	vec2 uv = (vec2(idx, 0.0) + vec2(0.5)) / vec2(61.0, 1.0);
	vec4 s = texture(state_tex, uv);
	if (mode == 0) {
		COLOR = s;
	} else if (mode == 1) {
		COLOR = vec4(0.5, 0.25, 0.75, 1.0);
	} else if (mode == 2) {
		COLOR = vec4(0.0);
	} else {
		COLOR = vec4(s.rgb * 0.5, s.a * 0.5);
	}
}
