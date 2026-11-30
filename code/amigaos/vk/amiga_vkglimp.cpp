/*
 * AmigaOS 3.x display code on top of vulkan.library (Vulkan 1.1: VulkanV3D
 * on the PiStorm's Pi 4 GPU, QuarkTex NG in WinUAE): the Vulkan build,
 * jk2sp_vk. An experiment; the MiniGL build is amiga_glimp.cpp, and this
 * file follows it.
 *
 * Full screen: a B G R A screen of the mode's size with a backdrop window
 * for input. Windowed: a window on the Workbench, which has to be a 32-bit
 * screen. The size drawn at is what the surface says: the server may make
 * it smaller than the screen and scale the picture up (V3DVK_UPSCALE).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <exec/exec.h>
#include <intuition/intuition.h>
#include <graphics/modeid.h>

#include <proto/exec.h>
#include <proto/intuition.h>

#include "../../renderer/tr_local.h"
void QDECL Sys_Error( const char *error, ... );

#include "../amiga_glimp.h"
#include "amiga_vk.h"

struct Window *amiga_inputwindow;
int mousevisible;

int amiga_speeds;
unsigned int amiga_drawMicros, amiga_drawCalls, amiga_drawIndexes;
unsigned int amiga_soundMicros;

/* The vertex colour and GL_ADD work with two textures here (the shaders
   do them); tr_shader.cpp asks. */
int amiga_mtexVertexColor = 1;

static cvar_t *r_amigaspeeds;

/* 1: the frame goes to the screen through the game's gamma ramp (a last
   pass), which gives the renderer its overbright lighting as on a PC with a
   hardware gamma table. 0: no such pass; gamma is baked into the textures
   and the lighting brightened (r_amigabright), as in the MiniGL build. */
static cvar_t *r_vkgamma;

/* Beyond GL 1.x; -1 (the default): on in WinUAE (QuarkTex NG, the PC's GPU
   draws), off on the A1200 (the Pi's). All need a vid_restart. */
static cvar_t *r_vkmsaa;           /* 0, 2, 4 */
static cvar_t *r_vkaniso;          /* anisotropic filtering: 0, 2..16 */
static cvar_t *r_vkbloom;          /* bright parts glow */
static cvar_t *r_vkstencil;        /* a stencil buffer: shadow volumes (cg_shadows 2) */
static cvar_t *r_vkbloomThreshold; /* these two at once */
static cvar_t *r_vkbloomIntensity;

static int glctx;
static int libopen;

static UWORD *blankpointer;

static void GLimp_HidePointer( void )
{
	if ( amiga_inputwindow && blankpointer )
		SetPointer( amiga_inputwindow, blankpointer, 1, 16, 0, 0 );

	mousevisible = 0;
}

static void GLimp_InitExtensions( void )
{
	qglMultiTexCoord2fARB = 0;
	qglActiveTextureARB = 0;
	qglClientActiveTextureARB = 0;
	qglLockArraysEXT = 0;
	qglUnlockArraysEXT = 0;
	qglPointParameterfEXT = 0;
	qglPointParameterfvEXT = 0;

	glConfig.textureEnvAddAvailable = qfalse;
	glConfig.textureCompression = TC_NONE;
	glConfig.textureFilterAnisotropicAvailable = qfalse;
	glConfig.clampToEdgeAvailable = qtrue;
	ri.Cvar_Set( "r_ext_texture_filter_anisotropic_avail", "0" );

	if ( !r_allowExtensions->integer )
	{
		ri.Printf( PRINT_ALL, "*** IGNORING OPENGL EXTENSIONS ***\n" );
		return;
	}

	glConfig.maxActiveTextures = 2;
	if ( r_ext_multitexture->integer )
	{
		qglMultiTexCoord2fARB = vk_glMultiTexCoord2fARB;
		qglActiveTextureARB = vk_glActiveTextureARB;
		qglClientActiveTextureARB = vk_glClientActiveTextureARB;
		ri.Printf( PRINT_ALL, "...using GL_ARB_multitexture (2 units, shaders)\n" );

		/* GL_ADD is one line of the fragment shader here. */
		if ( r_ext_texture_env_add->integer )
		{
			glConfig.textureEnvAddAvailable = qtrue;
			ri.Printf( PRINT_ALL, "...using GL_EXT_texture_env_add\n" );
		}
	}
	else
	{
		ri.Printf( PRINT_ALL, "...not using GL_ARB_multitexture\n" );
	}

	/* The locked range is what a draw copies to the GPU. */
	if ( r_ext_compiled_vertex_array->integer )
	{
		qglLockArraysEXT = vk_glLockArraysEXT;
		qglUnlockArraysEXT = vk_glUnlockArraysEXT;
		ri.Printf( PRINT_ALL, "...using GL_EXT_compiled_vertex_array\n" );
	}
}

static qboolean GLimp_CreateContext( qboolean fullscreen, int width, int height )
{
	struct Window *inputWindow = NULL;
	int drawWidth = 0, drawHeight = 0;

	ri.Printf( PRINT_ALL, "...creating %dx%d %s Vulkan context\n", width, height,
		fullscreen ? "fullscreen" : "windowed" );

	vkgl_options_t options;
	vkgl_info_t info;

	options.vsync = r_swapInterval->integer ? 1 : 0;
	options.gamma = r_vkgamma->integer ? 1 : 0;
	options.msaa = r_vkmsaa->integer;
	options.aniso = r_vkaniso->integer;
	options.bloom = r_vkbloom->integer;
	options.stencil = r_vkstencil->integer;
	if ( !VKGL_CreateContext( width, height, fullscreen ? 1 : 0, &options, &inputWindow, &drawWidth, &drawHeight ) )
	{
		ri.Printf( PRINT_ALL, "...failed: %s\n", VKGL_ErrorText() );
		return qfalse;
	}

	amiga_inputwindow = inputWindow;
	if ( amiga_inputwindow )
		amiga_inputwindow->Flags |= WFLG_RMBTRAP;

	/* the renderer draws at the surface's size */
	if ( drawWidth != width || drawHeight != height )
	{
		ri.Printf( PRINT_ALL, "...drawing at %dx%d, the server scales it up to %dx%d\n",
			drawWidth, drawHeight, width, height );
	}
	glConfig.vidWidth = drawWidth;
	glConfig.vidHeight = drawHeight;

	VKGL_GetInfo( &info );
	ri.Printf( PRINT_ALL, "...%s: MSAA %d, anisotropic filtering %d, bloom %s, gamma pass %s, stencil %d bits\n",
		info.host ? "QuarkTex NG (WinUAE)" : "VulkanV3D", info.msaa, info.aniso, info.bloom ? "on" : "off",
		info.gamma ? "on" : "off", info.stencilBits );

	/* Shadow volumes in WinUAE: the stencil buffer is there and the PC's
	   GPU has the time. Only when the stencil choice was left to the device
	   and the shadows are the simple ones amiga.cfg sets. */
	if ( info.host && info.stencilBits && r_vkstencil->integer < 0 )
	{
		cvar_t *shadows = ri.Cvar_Get( "cg_shadows", "1", 0 );

		if ( shadows->integer == 1 )
			ri.Cvar_Set( "cg_shadows", "2" );
	}

	glConfig.colorBits = 32;
	glConfig.depthBits = 24;
	glConfig.stencilBits = info.stencilBits;
	glConfig.isFullscreen = fullscreen;
	glConfig.deviceSupportsGamma = r_vkgamma->integer ? qtrue : qfalse;
	return qtrue;
}

void GLimp_Init( void )
{
	qboolean fullscreen;
	int width, height;

	ri.Printf( PRINT_ALL, "Initializing vulkan.library display\n" );

	r_amigaspeeds = ri.Cvar_Get( "r_amigaspeeds", "0", 0 );
	r_vkgamma = ri.Cvar_Get( "r_vkgamma", "1", CVAR_ARCHIVE | CVAR_LATCH );
	r_vkmsaa = ri.Cvar_Get( "r_vkmsaa", "-1", CVAR_ARCHIVE | CVAR_LATCH );
	r_vkaniso = ri.Cvar_Get( "r_vkaniso", "-1", CVAR_ARCHIVE | CVAR_LATCH );
	r_vkbloom = ri.Cvar_Get( "r_vkbloom", "-1", CVAR_ARCHIVE | CVAR_LATCH );
	r_vkstencil = ri.Cvar_Get( "r_vkstencil", "-1", CVAR_ARCHIVE | CVAR_LATCH );
	r_vkbloomThreshold = ri.Cvar_Get( "r_vkbloomThreshold", "0.5", CVAR_ARCHIVE );
	r_vkbloomIntensity = ri.Cvar_Get( "r_vkbloomIntensity", "1.0", CVAR_ARCHIVE );

	if ( !R_GetModeInfo( &glConfig.vidWidth, &glConfig.vidHeight, &glConfig.windowAspect, r_mode->integer ) )
	{
		glConfig.vidWidth = 640;
		glConfig.vidHeight = 480;
		glConfig.windowAspect = 1.0f;
	}
	width = glConfig.vidWidth;
	height = glConfig.vidHeight;

	if ( !VKGL_Open() )
	{
		Sys_Error( "Unable to open vulkan.library (LIBS:, or loaded with Start-Vulkan)\n" );
		return;
	}
	libopen = 1;

	fullscreen = r_fullscreen->integer ? qtrue : qfalse;
	if ( !GLimp_CreateContext( fullscreen, width, height ) )
	{
		ri.Printf( PRINT_ALL, "...trying the other display mode\n" );
		fullscreen = fullscreen ? qfalse : qtrue;
		if ( !GLimp_CreateContext( fullscreen, width, height ) )
		{
			GLimp_Shutdown();
			Sys_Error( "Unable to create a Vulkan context for %dx%d\n", width, height );
			return;
		}
	}
	glctx = 1;

	ri.Cvar_Set( "r_fullscreen", fullscreen ? "1" : "0" );
	r_fullscreen->modified = qfalse;

	ri.Printf( PRINT_ALL, "...device: %s\n", VKGL_DeviceName() );

	/* No display lock here, unlike MiniGL: console output can go out as it
	   comes. */
	amiga_holdconsole = 0;

	blankpointer = (UWORD *)AllocVec( 6 * sizeof( UWORD ), MEMF_CHIP | MEMF_CLEAR );
	GLimp_HidePointer();

	glConfig.vendor_string = (const char *)vk_glGetString( GL_VENDOR );
	glConfig.renderer_string = (const char *)vk_glGetString( GL_RENDERER );
	glConfig.version_string = (const char *)vk_glGetString( GL_VERSION );
	glConfig.extensions_string = (const char *)vk_glGetString( GL_EXTENSIONS );

	glConfig.maxTextureSize = 0;
	vk_glGetIntegerv( GL_MAX_TEXTURE_SIZE, &glConfig.maxTextureSize );
	if ( glConfig.maxTextureSize <= 0 )
		glConfig.maxTextureSize = 2048;

	GLimp_InitExtensions();
}

void GLimp_Shutdown( void )
{
	Amiga_Trace( "GLimp_Shutdown" );
	if ( glctx )
	{
		amiga_inputwindow = 0;
		Amiga_Trace( "VKGL_DestroyContext" );
		VKGL_DestroyContext();
		glctx = 0;
	}

	if ( blankpointer )
	{
		FreeVec( blankpointer );
		blankpointer = 0;
	}

	if ( libopen )
	{
		VKGL_Close();
		libopen = 0;
	}

	memset( &glConfig, 0, sizeof( glConfig ) );
	memset( &glState, 0, sizeof( glState ) );
}

void GLimp_LogComment( char *comment )
{
}

void GLimp_EndFrame( void )
{
	unsigned int start, draws, vertexes, uploads, pipelines;

	VKGL_SetBloom( r_vkbloomThreshold->value, r_vkbloomIntensity->value );
	if ( !amiga_speeds )
	{
		VKGL_SwapBuffers();
		amiga_speeds = r_amigaspeeds->integer;
		return;
	}

	start = Amiga_Micros();
	VKGL_SwapBuffers();
	start = Amiga_Micros() - start;

	VKGL_Stats( &draws, &vertexes, &uploads, &pipelines );
	ri.Printf( PRINT_ALL, "amiga: swap %u.%u sound %u.%u draws %u vertexes %u uploads %u pipelines %u\n",
		start / 1000, start / 100 % 10, amiga_soundMicros / 1000, amiga_soundMicros / 100 % 10,
		draws, vertexes, uploads, pipelines & 0xffff );
	if ( pipelines >> 16 )
		ri.Printf( PRINT_ALL, "amiga: stencil draws %u\n", pipelines >> 16 );

	amiga_drawMicros = amiga_drawCalls = amiga_drawIndexes = amiga_soundMicros = 0;
	amiga_speeds = r_amigaspeeds->integer;
}

void *GLimp_RendererSleep( void )
{
	return 0;
}

qboolean GLimp_SpawnRenderThread( void ( *function )( void ) )
{
	return qfalse;
}

void GLimp_FrontEndSleep( void )
{
}

void GLimp_WakeRenderer( void *data )
{
}

void GLimp_SetGamma( unsigned char red[256], unsigned char green[256], unsigned char blue[256] )
{
	VKGL_SetGamma( red, green, blue );
}

void GLimp_Frame( void )
{
}
