/*
OpenGL ES 3.2 compatibility layer for the fixed-function renderergl1 front end.

renderergl1 talks to GL through the qgl* function pointers declared in
renderercommon/qgl.h (fixed-function OpenGL 1.x calls). ES 3.x has no fixed
function pipeline, so ESC_Init() points those pointers either straight at the
ES entry points (calls that ES shares with GL 1.x) or at the emulation in
es_compat.c (matrix stack, client vertex arrays, glBegin/glEnd, TexEnv, alpha
test, one clip plane), which renders through a single ES 3.0 shader program.
*/
#ifndef ES_COMPAT_H
#define ES_COMPAT_H

#include "tr_local.h"

// Needs a current ES 3.x context. Fills every qgl* pointer renderergl1 declares.
qboolean ESC_Init( void );
void ESC_Shutdown( void );
void ESC_InvalidateDepthStencil( void );
void ESC_BeginFrame( void );	// start of a frame: bind the render-scale target if enabled
void ESC_EndFrame( void );	// before the swap: stretch the render-scale target, advance streaming buffers

#endif
