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

#ifndef GL_COMPRESSED_RGB8_ETC2
#define GL_COMPRESSED_RGB8_ETC2 0x9274
#endif
#ifndef GL_COMPRESSED_RGBA8_ETC2_EAC
#define GL_COMPRESSED_RGBA8_ETC2_EAC 0x9278
#endif

// Needs a current ES 3.x context. Fills every qgl* pointer renderergl1 declares.
qboolean ESC_Init( void );
void ESC_Shutdown( void );
void ESC_InvalidateDepthStencil( void );
qboolean ESC_HasETC2( void );

#endif
