/*
 * The display side of the Vulkan build: what amiga_vkglimp.cpp calls in
 * amiga_vkgl.c (the only file that sees Vulkan's headers).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef AMIGA_VK_H
#define AMIGA_VK_H

struct Window;

#ifdef __cplusplus
extern "C" {
#endif

int VKGL_Open( void );
void VKGL_Close( void );

/* Opens the screen (fullscreen) or the window and everything Vulkan needs.
   The size the renderer draws at comes back in drawWidth/drawHeight: the
   server may ask for a smaller picture than the screen and scale it up
   (V3DVK_UPSCALE). 0 and VKGL_ErrorText() on failure. */
/* What a context does beyond GL 1.x; -1: decided by the device (on with
   QuarkTex NG in WinUAE, where the PC's GPU draws; off on the Pi). */
typedef struct {
	int vsync;
	int gamma;      /* the last pass through the game's gamma ramp: 0 or 1 */
	int msaa;       /* 0, 2, 4 or -1 */
	int aniso;      /* 0, 2..16 or -1 */
	int bloom;      /* 0, 1 or -1 */
	int stencil;    /* 0, 1 or -1: a stencil buffer (shadow volumes) */
} vkgl_options_t;

/* What the context ended up with. */
typedef struct {
	int host;       /* QuarkTex NG */
	int msaa, aniso, bloom, gamma, stencilBits;
} vkgl_info_t;

int VKGL_CreateContext( int width, int height, int fullscreen, const vkgl_options_t *options,
	struct Window **inputWindow, int *drawWidth, int *drawHeight );
void VKGL_GetInfo( vkgl_info_t *info );

/* The bloom's threshold (0..0.95, of the shown brightness) and strength. */
void VKGL_SetBloom( float threshold, float intensity );

/* With gammaPass: the game's gamma ramp, which the last pass of every frame
   puts the picture through. */
void VKGL_SetGamma( const unsigned char *red, const unsigned char *green, const unsigned char *blue );
const char *VKGL_ErrorText( void );
const char *VKGL_DeviceName( void );
void VKGL_DestroyContext( void );
void VKGL_SwapBuffers( void );

/* Counted since the last call: draws, vertexes, texture uploads; and the
   number of pipelines made so far. */
void VKGL_Stats( unsigned int *draws, unsigned int *vertexes, unsigned int *uploads, unsigned int *pipelines );

#ifdef __cplusplus
}
#endif

#endif
