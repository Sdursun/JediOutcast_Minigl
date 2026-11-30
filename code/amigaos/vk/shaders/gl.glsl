// Shared by the three fragment shaders: texture environment, alpha test and
// the user clip plane (glClipPlane: mirrors and portals).
// env: 0 modulate, 1 replace, 2 decal, 3 add.
// afunc: 0 none, 1 greater, 2 less, 3 greater or equal.
layout(push_constant) uniform Push {
	mat4 mvp;
	vec4 clip;      // the clip plane in the draw's object space; (0,0,0,1) when off
	int env0;
	int env1;
	int afunc;
	float aref;
} pc;
layout(location = 0) in vec4 v_col;
layout(location = 1) in vec2 v_tc0;
layout(location = 2) in vec2 v_tc1;
layout(location = 3) in float v_clip;
layout(location = 0) out vec4 o_col;
vec4 env(vec4 c, vec4 t, int mode)
{
	if (mode == 1) return t;
	if (mode == 2) return vec4(mix(c.rgb, t.rgb, t.a), c.a);
	if (mode == 3) return vec4(c.rgb + t.rgb, c.a * t.a);
	return c * t;
}
void atest(float a)
{
	if (v_clip < 0.0) discard;
	if (pc.afunc == 1) { if (!(a > pc.aref)) discard; }
	else if (pc.afunc == 2) { if (!(a < pc.aref)) discard; }
	else if (pc.afunc == 3) { if (!(a >= pc.aref)) discard; }
}
