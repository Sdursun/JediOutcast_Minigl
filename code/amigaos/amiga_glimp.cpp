/*
 * AmigaOS 3.x display code on top of minigl.library (PiStorm3D and any
 * other minigl.library implementation).
 *
 * Based on the MorphOS port by Mark Olsen.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <exec/exec.h>
#include <intuition/intuition.h>

#include <proto/exec.h>
#include <proto/intuition.h>

#include "../renderer/tr_local.h"
void QDECL Sys_Error( const char *error, ... );

/* Not client.h: it brings the ui's Window typedef, which clashes with
   Intuition's struct Window in C++. */

#include "amiga_glimp.h"

struct Window *amiga_inputwindow;
int mousevisible;

int amiga_speeds;
unsigned int amiga_drawMicros, amiga_drawCalls, amiga_drawIndexes;

unsigned int amiga_soundMicros;

static BYTE gamepri;    /* the task's priority when the context was made */

static cvar_t *r_amigaspeeds;
static cvar_t *r_mglbuffers;

static int glctx;
static int miniglopen;

/* Blank 16x1 sprite for hiding the pointer. Sprite data must be in chip
   RAM: two control words, one line of image data, two terminator words. */
static UWORD *blankpointer;

static void stub_glMultiTexCoord2fARB(GLenum unit, GLfloat s, GLfloat t)
{
	glMultiTexCoord2fARB(unit, s, t);
}

static void stub_glActiveTextureARB(GLenum unit)
{
	glActiveTextureARB(unit);
}

static void stub_glClientActiveTextureARB(GLenum unit)
{
	glClientActiveTextureARB(unit);
}

static void stub_glLockArraysEXT(GLint first, GLint count)
{
	glLockArrays(first, count);
}

static void stub_glUnlockArraysEXT(void)
{
	glUnlockArrays();
}

static void GLimp_HidePointer(void)
{
	if (amiga_inputwindow && blankpointer)
		SetPointer(amiga_inputwindow, blankpointer, 1, 16, 0, 0);

	mousevisible = 0;
}

/*
 * What the driver does with two textures, measured rather than assumed.
 *
 * PiStorm3D 29.3 and 30.0 accept GL_ADD on the second texture unit but
 * multiply instead, and ignore the vertex colour whenever two textures are on
 * (the RTCW port's tests/gladdtest.c, A1200). QuarkTex in WinUAE gets both
 * right, and a later PiStorm3D may too. So draw three small quads into the back
 * buffer, read them back, and use what works:
 *
 *   texA + texB with GL_ADD      should be the sum of the two
 *   white * texB, colour 1/2     should be half of texB
 *   white * texB, colour 1       the reference for the one above
 *
 * The colours are far enough apart for a 16 bit display. Runs before the
 * renderer sets its own state (GL_SetDefaultState), and clears what it drew.
 */
#define PROBE_TEX 8
#define PROBE_QUAD 16

/* amiga_glimp.h: 0 when the vertex colour is lost with two textures. */
int amiga_mtexVertexColor = 1;

static GLuint GLimp_ProbeTexture(GLuint id, int r, int g, int b)
{
	static GLubyte data[PROBE_TEX * PROBE_TEX * 4];
	int i;

	for (i = 0; i < PROBE_TEX * PROBE_TEX; i++)
	{
		data[i * 4 + 0] = (GLubyte)r;
		data[i * 4 + 1] = (GLubyte)g;
		data[i * 4 + 2] = (GLubyte)b;
		data[i * 4 + 3] = 255;
	}

	glBindTexture(GL_TEXTURE_2D, id);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, PROBE_TEX, PROBE_TEX, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	return id;
}

static void GLimp_ProbeQuad(int x, GLuint tex0, GLuint tex1, GLint env, float colour)
{
	static const float s[4] = { 0, 1, 1, 0 };
	static const float t[4] = { 0, 0, 1, 1 };
	const float px[4] = { (float)x, (float)(x + PROBE_QUAD), (float)(x + PROBE_QUAD), (float)x };
	const float py[4] = { 0, 0, (float)PROBE_QUAD, (float)PROBE_QUAD };
	int i;

	glActiveTextureARB(GL_TEXTURE0_ARB);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, tex0);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	glActiveTextureARB(GL_TEXTURE1_ARB);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, tex1);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, env);

	glColor4f(colour, colour, colour, 1.0f);
	glBegin(GL_QUADS);
	for (i = 0; i < 4; i++)
	{
		glMultiTexCoord2fARB(GL_TEXTURE0_ARB, s[i], t[i]);
		glMultiTexCoord2fARB(GL_TEXTURE1_ARB, s[i], t[i]);
		glVertex2f(px[i], py[i]);
	}
	glEnd();

	glDisable(GL_TEXTURE_2D);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glActiveTextureARB(GL_TEXTURE0_ARB);
	glDisable(GL_TEXTURE_2D);
}

/* Centre pixel of the quad at x; GL counts rows from the bottom. */
static void GLimp_ProbeRead(int x, GLubyte *rgba)
{
	glReadPixels(x + PROBE_QUAD / 2, glConfig.vidHeight - 1 - PROBE_QUAD / 2, 1, 1,
		GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

static int GLimp_Near(int value, int expected)
{
	return value > expected - 20 && value < expected + 20;
}

/* Returns whether GL_ADD works; sets amiga_mtexVertexColor. */
static qboolean GLimp_ProbeMultitexture(void)
{
	/* Deleted again before the renderer binds its own numbers (1024 up). */
	GLuint ids[3] = { 0, 0, 0 };
	GLuint texA, texB, texW;
	GLubyte add[4], half[4], full[4];
	qboolean addworks;

	glViewport(0, 0, glConfig.vidWidth, glConfig.vidHeight);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0.0, (GLdouble)glConfig.vidWidth, (GLdouble)glConfig.vidHeight, 0.0, -1.0, 1.0);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);

	glGenTextures(3, ids);
	texA = GLimp_ProbeTexture(ids[0], 100, 100, 100);
	texB = GLimp_ProbeTexture(ids[1], 120, 60, 30);
	texW = GLimp_ProbeTexture(ids[2], 255, 255, 255);

	GLimp_ProbeQuad(0, texA, texB, GL_ADD, 1.0f);
	GLimp_ProbeQuad(2 * PROBE_QUAD, texW, texB, GL_MODULATE, 0.5f);
	GLimp_ProbeQuad(4 * PROBE_QUAD, texW, texB, GL_MODULATE, 1.0f);
	glFinish();

	GLimp_ProbeRead(0, add);
	GLimp_ProbeRead(2 * PROBE_QUAD, half);
	GLimp_ProbeRead(4 * PROBE_QUAD, full);

	glDeleteTextures(3, ids);
	glClear(GL_COLOR_BUFFER_BIT);
	glColor4f(1, 1, 1, 1);

	addworks = (GLimp_Near(add[0], 220) && GLimp_Near(add[1], 160) && GLimp_Near(add[2], 130)) ? qtrue : qfalse;
	amiga_mtexVertexColor = GLimp_Near(full[0], 120) && GLimp_Near(half[0], 60) && GLimp_Near(half[1], 30);

	ri.Printf(PRINT_ALL, "...two-texture test: GL_ADD %d %d %d (220 160 130) %s, vertex colour %d %d %d (60 30 15) %s\n",
		add[0], add[1], add[2], addworks ? "works" : "BROKEN",
		half[0], half[1], half[2], amiga_mtexVertexColor ? "works" : "IGNORED");

	return addworks;
}

static void GLimp_InitExtensions(void)
{
	GLint units;

	qglMultiTexCoord2fARB = 0;
	qglActiveTextureARB = 0;
	qglClientActiveTextureARB = 0;
	qglLockArraysEXT = 0;
	qglUnlockArraysEXT = 0;
	/* No point sprites: the weather effects draw quads instead. */
	qglPointParameterfEXT = 0;
	qglPointParameterfvEXT = 0;

	/* minigl.library has no gamma ramp, stencil buffer, texture compression,
	   anisotropic filtering or GL_CLAMP_TO_EDGE. GL_ADD is decided below. */
	glConfig.deviceSupportsGamma = qfalse;
	glConfig.textureEnvAddAvailable = qfalse;
	amiga_mtexVertexColor = 1;
	glConfig.textureCompression = TC_NONE;
	glConfig.textureFilterAnisotropicAvailable = qfalse;
	glConfig.clampToEdgeAvailable = qfalse;
	ri.Cvar_Set( "r_ext_texture_filter_anisotropic_avail", "0" );

	if (!r_allowExtensions->integer)
	{
		ri.Printf(PRINT_ALL, "*** IGNORING OPENGL EXTENSIONS ***\n");
		return;
	}

	/* MiniGL's multitexture and array locking are part of its core API
	   rather than advertised extensions, so ask for the unit count
	   directly. The query takes MiniGL's own enum value; the renderer's
	   GL_MAX_ACTIVE_TEXTURES_ARB (0x84E2) means nothing to it. */
	units = 0;
	glGetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, &units);
	glConfig.maxActiveTextures = units;

	if (r_ext_multitexture->integer && units > 1)
	{
		qglMultiTexCoord2fARB = stub_glMultiTexCoord2fARB;
		qglActiveTextureARB = stub_glActiveTextureARB;
		qglClientActiveTextureARB = stub_glClientActiveTextureARB;
		ri.Printf(PRINT_ALL, "...using GL_ARB_multitexture (%d units)\n", units);

		/* GL_ADD (texture_env_add): not in GL_EXTENSIONS, though the SDK has
		   it since 29.1. r_ext_texture_env_add 1 tests what the driver does
		   (GLimp_ProbeMultitexture), 2 uses it untested, 0 not at all. The
		   test also tells whether the vertex colour survives two textures. */
		if (GLimp_ProbeMultitexture() && r_ext_texture_env_add->integer)
			glConfig.textureEnvAddAvailable = qtrue;
		if (r_ext_texture_env_add->integer == 2)
			glConfig.textureEnvAddAvailable = qtrue;
		ri.Printf(PRINT_ALL, "...%s GL_EXT_texture_env_add\n",
			glConfig.textureEnvAddAvailable ? "using" : "not using");
		if (!amiga_mtexVertexColor)
			ri.Printf(PRINT_ALL, "...two textures only where the vertex colour is not needed\n");
	}
	else
	{
		ri.Printf(PRINT_ALL, "...not using GL_ARB_multitexture\n");
	}

	if (r_ext_compiled_vertex_array->integer)
	{
		qglLockArraysEXT = stub_glLockArraysEXT;
		qglUnlockArraysEXT = stub_glUnlockArraysEXT;
		ri.Printf(PRINT_ALL, "...using GL_EXT_compiled_vertex_array\n");
	}
	else
	{
		ri.Printf(PRINT_ALL, "...not using GL_EXT_compiled_vertex_array\n");
	}
}

static qboolean GLimp_CreateContext(qboolean fullscreen)
{
	int colorbits;
	int depthbits;

	colorbits = r_colorbits->integer;
	if (colorbits != 16 && colorbits != 24 && colorbits != 32)
		colorbits = 16;

	depthbits = r_depthbits->integer;
	if (depthbits != 16 && depthbits != 24)
		depthbits = 24;

	mglChooseWindowMode(fullscreen ? GL_FALSE : GL_TRUE);
	mglChoosePixelDepth(colorbits);
	mglChooseZBufferDepth(depthbits);
	/* PiStorm3D: the buffer count, not mglEnableSync, decides whether
	   mglSwitchDisplay waits for the display. */
	r_mglbuffers = ri.Cvar_Get("r_mglbuffers", "2", CVAR_ARCHIVE | CVAR_LATCH);
	mglChooseNumberOfBuffers(r_mglbuffers->integer == 3 ? 3 : 2);
	/* The renderer submits batches of up to SHADER_MAX_VERTEXES vertices
	   through glDrawElements. */
	mglChooseVertexBufferSize(SHADER_MAX_VERTEXES * 2);

	ri.Printf(PRINT_ALL, "...creating %dx%d %s context, %d bit colour, %d bit Z\n",
		glConfig.vidWidth, glConfig.vidHeight, fullscreen ? "fullscreen" : "windowed",
		colorbits, depthbits);

	if (!mglCreateContext(0, 0, glConfig.vidWidth, glConfig.vidHeight))
		return qfalse;

	glConfig.colorBits = colorbits;
	glConfig.depthBits = depthbits;
	glConfig.stencilBits = 0;
	glConfig.isFullscreen = fullscreen;

	return qtrue;
}

void GLimp_Init(void)
{
	qboolean fullscreen;

	ri.Printf(PRINT_ALL, "Initializing minigl.library display\n");

	r_amigaspeeds = ri.Cvar_Get("r_amigaspeeds", "0", 0);

	if (!R_GetModeInfo(&glConfig.vidWidth, &glConfig.vidHeight, &glConfig.windowAspect, r_mode->integer))
	{
		/* r_mode -2 (desktop size) and bad values fall back to 640x480. */
		glConfig.vidWidth = 640;
		glConfig.vidHeight = 480;
		glConfig.windowAspect = 1.0f;
	}

	if (!MiniGLOpen())
	{
		Sys_Error("Unable to open minigl.library (version %d or newer required)\n", MINIGL_VERSION);
		return;
	}
	miniglopen = 1;

	fullscreen = r_fullscreen->integer ? qtrue : qfalse;

	if (!GLimp_CreateContext(fullscreen))
	{
		ri.Printf(PRINT_ALL, "...failed, trying the other display mode\n");

		fullscreen = !fullscreen;
		if (!GLimp_CreateContext(fullscreen))
		{
			GLimp_Shutdown();
			Sys_Error("Unable to create a MiniGL context\n");
			return;
		}
	}
	glctx = 1;

	ri.Cvar_Set("r_fullscreen", fullscreen ? "1" : "0");
	r_fullscreen->modified = qfalse;

	mglEnableSync(r_swapInterval->integer ? GL_TRUE : GL_FALSE);

	/* Ask MiniGL to lock the display only while a frame is drawn. It still
	   holds the lock between frames (ClearPointer locked up on quit), so
	   nothing that needs the display -- Shell output, Intuition calls -- may
	   run while the context is open; see Sys_Print and GLimp_Frame. */
	mglLockMode(MGL_LOCK_AUTOMATIC);
	amiga_holdconsole = 1;
	gamepri = FindTask(NULL)->tc_Node.ln_Pri;

	amiga_inputwindow = (struct Window *)mglGetInputWindowHandle();
	if (amiga_inputwindow)
	{
		/* Keep the right button for the game instead of the menu bar. */
		amiga_inputwindow->Flags |= WFLG_RMBTRAP;
	}

	blankpointer = AllocVec(6 * sizeof(UWORD), MEMF_CHIP | MEMF_CLEAR);
	GLimp_HidePointer();

	glConfig.vendor_string = (const char *)glGetString(GL_VENDOR);
	glConfig.renderer_string = (const char *)glGetString(GL_RENDERER);
	glConfig.version_string = (const char *)glGetString(GL_VERSION);
	glConfig.extensions_string = (const char *)glGetString(GL_EXTENSIONS);
	if (!glConfig.vendor_string) glConfig.vendor_string = "";
	if (!glConfig.renderer_string) glConfig.renderer_string = "";
	if (!glConfig.version_string) glConfig.version_string = "";
	if (!glConfig.extensions_string) glConfig.extensions_string = "";

	/* The glimp's job in this renderer (win_glimp.cpp does the same). */
	glConfig.maxTextureSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &glConfig.maxTextureSize);
	if (glConfig.maxTextureSize <= 0)
		glConfig.maxTextureSize = 1024;

	GLimp_InitExtensions();
}

void GLimp_Shutdown(void)
{
	Amiga_Trace("GLimp_Shutdown");
	if (glctx)
	{
		/* No ClearPointer() here: it locked up the machine on quit, as MiniGL
		   still holds the display lock Intuition needs for it (see
		   GLimp_Frame). The window goes away with the context anyway. */
		amiga_inputwindow = 0;

		/* A fatal error can arrive in the middle of a frame (it did while
		   the ui loaded its images), with MiniGL holding the display lock
		   it takes for drawing; deleting the context then reset the
		   machine. Finishing the frame releases the lock in
		   MGL_LOCK_AUTOMATIC mode; outside a frame it just flips a page. */
		Amiga_Trace("mglSwitchDisplay");
		mglSwitchDisplay();

		Amiga_Trace("mglDeleteContext");
		mglDeleteContext();
		Amiga_Trace("mglDeleteContext done");
		glctx = 0;
		amiga_holdconsole = 0;
		Amiga_FlushConsole();
	}

	if (blankpointer)
	{
		FreeVec(blankpointer);
		blankpointer = 0;
	}

	if (miniglopen)
	{
		Amiga_Trace("MiniGLClose");
		MiniGLClose();
		Amiga_Trace("MiniGLClose done");
		miniglopen = 0;
	}

	memset(&glConfig, 0, sizeof(glConfig));
	memset(&glState, 0, sizeof(glState));
}

void GLimp_LogComment(char *comment)
{
}

/*
 * The frame to the screen, then the display lock released and the task's
 * priority put back.
 *
 * Found in the RTCW port on the A1200 (PiStorm3D minigl.library 30.0,
 * 2026-11-23): the game's priority was sometimes raised to 20, at least
 * once inside mglSwitchDisplay, and after a few minutes of play it stayed
 * there. The game never waits, so everything below 20 stopped: the input
 * commodities (no keys or mouse in the game), AHI's HDMI driver, the
 * network. The world went on and the player stood frozen until a level
 * load. With the priority put back after each frame it did not happen
 * again. This port draws the same way; not seen here, not waited for.
 */
static void SwitchDisplay(void)
{
	struct Task *me = FindTask(NULL);

	mglSwitchDisplay();
	mglUnlockDisplay();
	if (me->tc_Node.ln_Pri != gamepri)
		SetTaskPri(me, gamepri);
}

void GLimp_EndFrame(void)
{
	unsigned int start;

	if (!amiga_speeds)
	{
		SwitchDisplay();
		amiga_speeds = r_amigaspeeds->integer;
		return;
	}

	start = Amiga_Micros();
	SwitchDisplay();
	start = Amiga_Micros() - start;

	/* draw: glDrawElements (tr_shade.cpp counts it while amiga_speeds is
	   set), swap: mglSwitchDisplay, sound: S_Update's mixing */
	ri.Printf(PRINT_ALL, "amiga: draw %u.%u (%u calls, %u idx) swap %u.%u sound %u.%u\n",
		amiga_drawMicros / 1000, amiga_drawMicros / 100 % 10, amiga_drawCalls, amiga_drawIndexes,
		start / 1000, start / 100 % 10,
		amiga_soundMicros / 1000, amiga_soundMicros / 100 % 10);

	amiga_drawMicros = amiga_drawCalls = amiga_drawIndexes = amiga_soundMicros = 0;
	amiga_speeds = r_amigaspeeds->integer;
}

void *GLimp_RendererSleep(void)
{
	return 0;
}

qboolean GLimp_SpawnRenderThread(void (*function)(void))
{
	return qfalse;
}

void GLimp_FrontEndSleep(void)
{
}

void GLimp_WakeRenderer(void *data)
{
}

void GLimp_SetGamma(unsigned char red[256], unsigned char green[256], unsigned char blue[256])
{
}

/* Called once per frame from the main loop: show the pointer while the
   console is open in a window, so the user can get out of it. */
void GLimp_Frame(void)
{
	/* The pointer used to be shown while the console is open in a window.
	   SetPointer/ClearPointer need the display lock, which MiniGL keeps
	   between frames even in MGL_LOCK_AUTOMATIC mode (ClearPointer in
	   GLimp_Shutdown locked up the machine), so the pointer stays hidden
	   for as long as the context is open. */
}
