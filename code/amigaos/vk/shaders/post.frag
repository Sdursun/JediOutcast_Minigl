#version 450
#extension GL_GOOGLE_include_directive : require
// The last pass: the frame through the gamma ramp, the bloom added on top.
// p.x: the bloom's strength (0: none).
#include "post.glsl"
layout(set = 0, binding = 0) uniform sampler2D u_scene;
layout(set = 1, binding = 0) uniform sampler2D u_ramp;
layout(set = 2, binding = 0) uniform sampler2D u_bloom;
void main()
{
	vec3 c = ramp(u_ramp, texture(u_scene, v_uv).rgb);
	if (pc.p.x > 0.0)
		c += texture(u_bloom, v_uv).rgb * pc.p.x;
	o_col = vec4(c, 1.0);
}
