#version 450
#extension GL_GOOGLE_include_directive : require
// Bloom, the blur: nine Gaussian taps in five bilinear reads, one direction.
// p.xy: one pixel in that direction, in texture coordinates.
#include "post.glsl"
layout(set = 0, binding = 0) uniform sampler2D u_src;
void main()
{
	vec2 d = pc.p.xy;
	vec3 c = texture(u_src, v_uv).rgb * 0.2270270270;
	c += (texture(u_src, v_uv + d * 1.3846153846).rgb + texture(u_src, v_uv - d * 1.3846153846).rgb) * 0.3162162162;
	c += (texture(u_src, v_uv + d * 3.2307692308).rgb + texture(u_src, v_uv - d * 3.2307692308).rgb) * 0.0702702703;
	o_col = vec4(c, 1.0);
}
