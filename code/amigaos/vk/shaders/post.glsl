// Shared by the full screen passes: the game's gamma ramp (GLimp_SetGamma),
// 256 x 1, one channel each, as a PC's hardware gamma table would apply it.
layout(push_constant) uniform Push {
	vec4 p;
} pc;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
vec3 ramp(sampler2D r, vec3 c)
{
	c = clamp(c, 0.0, 1.0) * (255.0 / 256.0) + (0.5 / 256.0);
	return vec3(texture(r, vec2(c.r, 0.5)).r, texture(r, vec2(c.g, 0.5)).g, texture(r, vec2(c.b, 0.5)).b);
}
