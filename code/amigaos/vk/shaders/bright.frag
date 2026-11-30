#version 450
#extension GL_GOOGLE_include_directive : require
// Bloom, first pass: the scene at a quarter of its size (four bilinear taps
// cover the 4 x 4 pixels of a target pixel), through the gamma ramp, and
// only what is brighter than the threshold.
// p.xy: a scene pixel in texture coordinates, p.z: the threshold.
#include "post.glsl"
layout(set = 0, binding = 0) uniform sampler2D u_scene;
layout(set = 1, binding = 0) uniform sampler2D u_ramp;
void main()
{
	vec2 t = pc.p.xy;
	vec3 c = texture(u_scene, v_uv + vec2(-t.x, -t.y)).rgb + texture(u_scene, v_uv + vec2(t.x, -t.y)).rgb
	       + texture(u_scene, v_uv + vec2(-t.x, t.y)).rgb + texture(u_scene, v_uv + vec2(t.x, t.y)).rgb;
	c = ramp(u_ramp, c * 0.25);
	c = max(c - pc.p.z, 0.0) / max(1.0 - pc.p.z, 0.001);
	o_col = vec4(c, 1.0);
}
