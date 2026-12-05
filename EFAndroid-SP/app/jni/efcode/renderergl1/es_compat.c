/*
OpenGL ES 3.2 compatibility layer for the fixed-function renderergl1 front end.
See es_compat.h.
*/
#include "es_compat.h"
#include "tr_perf.h"

#include <SDL.h>
#include <string.h>
#include <math.h>

// ---------------------------------------------------------------------------
// The qgl* pointers renderergl1 calls (declared extern in tr_local.h / qgl.h)
// ---------------------------------------------------------------------------

#define GLE( ret, name, ... ) name##proc *qgl##name;
QGL_1_1_PROCS;
QGL_1_1_FIXED_FUNCTION_PROCS;
QGL_DESKTOP_1_1_PROCS;
QGL_DESKTOP_1_1_FIXED_FUNCTION_PROCS;
QGL_3_0_PROCS;
#undef GLE

void ( APIENTRYP qglActiveTextureARB )( GLenum texture );
void ( APIENTRYP qglClientActiveTextureARB )( GLenum texture );
void ( APIENTRYP qglMultiTexCoord2fARB )( GLenum target, GLfloat s, GLfloat t );
void ( APIENTRYP qglLockArraysEXT )( GLint first, GLsizei count );
void ( APIENTRYP qglUnlockArraysEXT )( void );

int qglMajorVersion, qglMinorVersion;
int qglesMajorVersion, qglesMinorVersion;

// ---------------------------------------------------------------------------
// The real ES entry points, under an es prefix so they cannot be confused with
// the qgl* names renderergl1 sees.
// ---------------------------------------------------------------------------

#define GLE( ret, name, ... ) static name##proc *es##name;
QGL_1_1_PROCS;
QGL_1_3_PROCS;
QGL_1_5_PROCS;
QGL_2_0_PROCS;
QGL_3_0_PROCS;
QGL_ES_1_1_PROCS;
QGL_ARB_framebuffer_object_PROCS;
QGL_ARB_vertex_array_object_PROCS;
#undef GLE

#define ESC_CORE_MISSING_MAX 16
static const char *esc_missing[ESC_CORE_MISSING_MAX];
static int esc_missingCount;

static void ESC_Load( void **slot, const char *name )
{
	*slot = SDL_GL_GetProcAddress( name );
	if ( !*slot && esc_missingCount < ESC_CORE_MISSING_MAX ) {
		esc_missing[esc_missingCount++] = name;
	}
}

// ---------------------------------------------------------------------------
// Emulated state
// ---------------------------------------------------------------------------

#define ESC_UNITS 2
#define ESC_MATRIX_DEPTH 16
#define ESC_IM_MAX 8192
#define ESC_VBO_MIN ( 4 * 1024 * 1024 )
#define ESC_IBO_MIN ( 1024 * 1024 )

// Persistently mapped streaming buffers (r_esStream 2): three segments, one per
// frame in flight. Interleaved vertex: pos 3xfloat, color 4xubyte, tc0, tc1.
#define ESC_PM_SEGS 3
#define ESC_PM_VSEG ( 8 * 1024 * 1024 )
#define ESC_PM_ISEG ( 2 * 1024 * 1024 )
#define ESC_PM_VERT 32

#ifndef GL_MAP_WRITE_BIT
#define GL_MAP_WRITE_BIT 0x0002
#endif
#define ESC_MAP_PERSISTENT 0x0040
#define ESC_MAP_COHERENT 0x0080
#define ESC_SYNC_GPU_DONE 0x9117
#define ESC_SYNC_FLUSH 0x00000001
#define ESC_TIMEOUT_EXPIRED 0x911B
#define ESC_WAIT_FAILED 0x911D
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#endif

enum { ESC_ATTR_POS = 0, ESC_ATTR_COLOR = 1, ESC_ATTR_TC0 = 2, ESC_ATTR_TC1 = 3 };

typedef struct {
	const void	*ptr;
	GLint		size;
	GLenum		type;
	GLsizei		stride;
	qboolean	enabled;
} escArray_t;

typedef struct {
	float m[ESC_MATRIX_DEPTH][16];
	int depth;
} escStack_t;

static struct {
	qboolean	ready;

	GLuint		program;
	GLint		uMvp, uMv, uClip, uClipOn, uTexMode0, uTexMode1, uAlphaFunc, uAlphaRef;
	GLuint		vao, vbo, ibo;
	void		( APIENTRY *invalidateFb )( GLenum, GLsizei, const GLenum * );

	// Persistent streaming buffers: draws append at *Off; the buffer is
	// orphaned only when full instead of once per draw.
	GLsizeiptr	vboCap, iboCap;
	GLintptr	vboOff, iboOff;
	qboolean	ring;

	// Persistently mapped interleaved streaming (r_esStream 2)
	qboolean	pm;
	GLuint		pmVao, pmVbo, pmIbo, curVao;
	byte		*pmV, *pmI;
	int			pmSeg;
	GLintptr	pmVOff, pmIOff;
	void		*pmFence[ESC_PM_SEGS];

	// Render scale (r_renderScale < 1): draw to an offscreen target, upscale at swap
	qboolean	scaleOn;			// target bound for this frame
	qboolean	scaleWanted;
	GLuint		sFbo, sColor, sDepth;
	int			sw, sh, natW, natH;
	float		scale;

	// Last uniform values sent, so unchanged state is not re-uploaded.
	qboolean	uniValid;
	float		lastMvp[16], lastMv[16], lastClip[4];
	int			lastClipOn, lastTm0, lastTm1, lastAlphaFunc;
	float		lastAlphaRef;

	escStack_t	stackMV, stackProj;
	escStack_t	*cur;

	int			unit, clientUnit;
	qboolean	tex2d[ESC_UNITS];
	GLenum		texEnv[ESC_UNITS];

	qboolean	alphaTest;
	GLenum		alphaFunc;
	float		alphaRef;

	qboolean	clipOn;
	float		clipEye[4];

	float		color[4];
	float		texCoord[ESC_UNITS][2];

	escArray_t	pos, col, tc[ESC_UNITS];

	// glBegin/glEnd
	qboolean	inBegin;
	GLenum		beginMode;
	int			imCount;
	float		imPos[ESC_IM_MAX][3];
	float		imCol[ESC_IM_MAX][4];
	float		imTc[ESC_UNITS][ESC_IM_MAX][2];
	unsigned short imIdx[ESC_IM_MAX * 3 / 2];
} esc;

// ---------------------------------------------------------------------------
// Matrix helpers (column-major, like GL)
// ---------------------------------------------------------------------------

static void Mat_Identity( float *m )
{
	memset( m, 0, 16 * sizeof( float ) );
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void Mat_Mul( const float *a, const float *b, float *out )
{
	float r[16];
	int c, row, k;

	for ( c = 0; c < 4; c++ ) {
		for ( row = 0; row < 4; row++ ) {
			float s = 0;
			for ( k = 0; k < 4; k++ ) {
				s += a[k * 4 + row] * b[c * 4 + k];
			}
			r[c * 4 + row] = s;
		}
	}
	memcpy( out, r, sizeof( r ) );
}

static qboolean Mat_Invert( const float *m, float *out )
{
	double a[4][8];
	int i, j, k;

	for ( i = 0; i < 4; i++ ) {
		for ( j = 0; j < 4; j++ ) {
			a[i][j] = m[j * 4 + i];
			a[i][j + 4] = ( i == j ) ? 1.0 : 0.0;
		}
	}
	for ( i = 0; i < 4; i++ ) {
		int piv = i;
		double d;

		for ( k = i + 1; k < 4; k++ ) {
			if ( fabs( a[k][i] ) > fabs( a[piv][i] ) ) {
				piv = k;
			}
		}
		if ( fabs( a[piv][i] ) < 1e-12 ) {
			return qfalse;
		}
		if ( piv != i ) {
			for ( j = 0; j < 8; j++ ) {
				double t = a[i][j];
				a[i][j] = a[piv][j];
				a[piv][j] = t;
			}
		}
		d = a[i][i];
		for ( j = 0; j < 8; j++ ) {
			a[i][j] /= d;
		}
		for ( k = 0; k < 4; k++ ) {
			if ( k != i ) {
				double f = a[k][i];
				for ( j = 0; j < 8; j++ ) {
					a[k][j] -= f * a[i][j];
				}
			}
		}
	}
	for ( i = 0; i < 4; i++ ) {
		for ( j = 0; j < 4; j++ ) {
			out[j * 4 + i] = (float)a[i][j + 4];
		}
	}
	return qtrue;
}

static float *Mat_Top( void )
{
	return esc.cur->m[esc.cur->depth];
}

// ---------------------------------------------------------------------------
// Shader
// ---------------------------------------------------------------------------

static const char *esc_vs =
	"#version 300 es\n"
	"precision highp float;\n"
	"layout(location=0) in vec4 aPos;\n"
	"layout(location=1) in vec4 aColor;\n"
	"layout(location=2) in vec2 aTC0;\n"
	"layout(location=3) in vec2 aTC1;\n"
	"uniform mat4 uMvp;\n"
	"uniform mat4 uMv;\n"
	"uniform vec4 uClip;\n"
	"out vec4 vColor;\n"
	"out vec2 vTC0;\n"
	"out vec2 vTC1;\n"
	"out float vClip;\n"
	"void main() {\n"
	"  gl_Position = uMvp * aPos;\n"
	"  vColor = aColor;\n"
	"  vTC0 = aTC0;\n"
	"  vTC1 = aTC1;\n"
	"  vClip = dot( uMv * aPos, uClip );\n"
	"}\n";

static const char *esc_fs =
	"#version 300 es\n"
	"precision highp float;\n"
	"in vec4 vColor;\n"
	"in vec2 vTC0;\n"
	"in vec2 vTC1;\n"
	"in float vClip;\n"
	"uniform sampler2D uTex0;\n"
	"uniform sampler2D uTex1;\n"
	"uniform int uClipOn;\n"
	"uniform int uTexMode0;\n"
	"uniform int uTexMode1;\n"
	"uniform int uAlphaFunc;\n"
	"uniform float uAlphaRef;\n"
	"out vec4 fragColor;\n"
	// mode: 0 off, 1 MODULATE, 2 REPLACE, 3 DECAL, 4 ADD
	"vec4 texEnv( vec4 c, vec4 t, int mode ) {\n"
	"  if ( mode == 1 ) return c * t;\n"
	"  if ( mode == 2 ) return t;\n"
	"  if ( mode == 3 ) return vec4( mix( c.rgb, t.rgb, t.a ), c.a );\n"
	"  if ( mode == 4 ) return vec4( c.rgb + t.rgb, c.a * t.a );\n"
	"  return c;\n"
	"}\n"
	"void main() {\n"
	"  if ( uClipOn != 0 && vClip < 0.0 ) discard;\n"
	"  vec4 c = vColor;\n"
	"  if ( uTexMode0 != 0 ) c = texEnv( c, texture( uTex0, vTC0 ), uTexMode0 );\n"
	"  if ( uTexMode1 != 0 ) c = texEnv( c, texture( uTex1, vTC1 ), uTexMode1 );\n"
	// uAlphaFunc: 0 disabled, otherwise GL func - GL_NEVER + 1
	"  if ( uAlphaFunc != 0 ) {\n"
	"    bool pass = true;\n"
	"    if ( uAlphaFunc == 1 ) pass = false;\n"
	"    else if ( uAlphaFunc == 2 ) pass = c.a < uAlphaRef;\n"
	"    else if ( uAlphaFunc == 3 ) pass = c.a == uAlphaRef;\n"
	"    else if ( uAlphaFunc == 4 ) pass = c.a <= uAlphaRef;\n"
	"    else if ( uAlphaFunc == 5 ) pass = c.a > uAlphaRef;\n"
	"    else if ( uAlphaFunc == 6 ) pass = c.a != uAlphaRef;\n"
	"    else if ( uAlphaFunc == 7 ) pass = c.a >= uAlphaRef;\n"
	"    if ( !pass ) discard;\n"
	"  }\n"
	"  fragColor = c;\n"
	"}\n";

static GLuint ESC_Compile( GLenum type, const char *src )
{
	GLuint sh = esCreateShader( type );
	GLint ok = 0;

	esShaderSource( sh, 1, &src, NULL );
	esCompileShader( sh );
	esGetShaderiv( sh, GL_COMPILE_STATUS, &ok );
	if ( !ok ) {
		char log[1024];
		log[0] = 0;
		esGetShaderInfoLog( sh, sizeof( log ), NULL, log );
		ri.Printf( PRINT_WARNING, "ES3: %s shader failed: %s\n", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log );
		esDeleteShader( sh );
		return 0;
	}
	return sh;
}

static qboolean ESC_BuildProgram( void )
{
	GLuint vs, fs;
	GLint ok = 0;

	vs = ESC_Compile( GL_VERTEX_SHADER, esc_vs );
	fs = ESC_Compile( GL_FRAGMENT_SHADER, esc_fs );
	if ( !vs || !fs ) {
		return qfalse;
	}
	esc.program = esCreateProgram();
	esAttachShader( esc.program, vs );
	esAttachShader( esc.program, fs );
	esLinkProgram( esc.program );
	esDeleteShader( vs );
	esDeleteShader( fs );
	esGetProgramiv( esc.program, GL_LINK_STATUS, &ok );
	if ( !ok ) {
		char log[1024];
		log[0] = 0;
		esGetProgramInfoLog( esc.program, sizeof( log ), NULL, log );
		ri.Printf( PRINT_WARNING, "ES3: program link failed: %s\n", log );
		return qfalse;
	}
	esc.uMvp = esGetUniformLocation( esc.program, "uMvp" );
	esc.uMv = esGetUniformLocation( esc.program, "uMv" );
	esc.uClip = esGetUniformLocation( esc.program, "uClip" );
	esc.uClipOn = esGetUniformLocation( esc.program, "uClipOn" );
	esc.uTexMode0 = esGetUniformLocation( esc.program, "uTexMode0" );
	esc.uTexMode1 = esGetUniformLocation( esc.program, "uTexMode1" );
	esc.uAlphaFunc = esGetUniformLocation( esc.program, "uAlphaFunc" );
	esc.uAlphaRef = esGetUniformLocation( esc.program, "uAlphaRef" );

	esUseProgram( esc.program );
	esUniform1i( esGetUniformLocation( esc.program, "uTex0" ), 0 );
	esUniform1i( esGetUniformLocation( esc.program, "uTex1" ), 1 );
	return qtrue;
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

static int ESC_TypeSize( GLenum type )
{
	switch ( type ) {
	case GL_UNSIGNED_BYTE:
	case GL_BYTE:
		return 1;
	case GL_UNSIGNED_SHORT:
	case GL_SHORT:
		return 2;
	default:
		return 4;
	}
}

static int ESC_TexModeValue( int unit )
{
	if ( !esc.tex2d[unit] ) {
		return 0;
	}
	switch ( esc.texEnv[unit] ) {
	case GL_REPLACE: return 2;
	case GL_DECAL: return 3;
	case GL_ADD: return 4;
	default: return 1;
	}
}

static void ESC_UploadUniforms( void )
{
	float mvp[16];

	const float *mv = esc.stackMV.m[esc.stackMV.depth];
	int clipOn = esc.clipOn ? 1 : 0;
	int tm0 = ESC_TexModeValue( 0 ), tm1 = ESC_TexModeValue( 1 );
	int af = esc.alphaTest ? (int)( esc.alphaFunc - GL_NEVER ) + 1 : 0;
	qboolean all = !esc.uniValid;

	Mat_Mul( esc.stackProj.m[esc.stackProj.depth], mv, mvp );
	if ( all ) {
		esUseProgram( esc.program );
	}
	if ( all || memcmp( mvp, esc.lastMvp, sizeof( mvp ) ) ) {
		esUniformMatrix4fv( esc.uMvp, 1, GL_FALSE, mvp );
		memcpy( esc.lastMvp, mvp, sizeof( mvp ) );
	}
	if ( all || memcmp( mv, esc.lastMv, sizeof( esc.lastMv ) ) ) {
		esUniformMatrix4fv( esc.uMv, 1, GL_FALSE, mv );
		memcpy( esc.lastMv, mv, sizeof( esc.lastMv ) );
	}
	if ( all || memcmp( esc.clipEye, esc.lastClip, sizeof( esc.lastClip ) ) ) {
		esUniform4f( esc.uClip, esc.clipEye[0], esc.clipEye[1], esc.clipEye[2], esc.clipEye[3] );
		memcpy( esc.lastClip, esc.clipEye, sizeof( esc.lastClip ) );
	}
	if ( all || clipOn != esc.lastClipOn ) {
		esUniform1i( esc.uClipOn, clipOn );
		esc.lastClipOn = clipOn;
	}
	if ( all || tm0 != esc.lastTm0 ) {
		esUniform1i( esc.uTexMode0, tm0 );
		esc.lastTm0 = tm0;
	}
	if ( all || tm1 != esc.lastTm1 ) {
		esUniform1i( esc.uTexMode1, tm1 );
		esc.lastTm1 = tm1;
	}
	if ( all || af != esc.lastAlphaFunc ) {
		esUniform1i( esc.uAlphaFunc, af );
		esc.lastAlphaFunc = af;
	}
	if ( all || esc.alphaRef != esc.lastAlphaRef ) {
		esUniform1f( esc.uAlphaRef, esc.alphaRef );
		esc.lastAlphaRef = esc.alphaRef;
	}
	esc.uniValid = qtrue;
}

static int ESC_ArrayBytes( const escArray_t *a, int vertices )
{
	int elem = a->size * ESC_TypeSize( a->type );
	int stride = a->stride ? a->stride : elem;

	return ( vertices - 1 ) * stride + elem;
}

static void ( APIENTRY *pBufferStorage )( GLenum, GLsizeiptr, const void *, GLbitfield );
static void *( APIENTRY *pMapBufferRange )( GLenum, GLintptr, GLsizeiptr, GLbitfield );
static void *( APIENTRY *pFenceSync )( GLenum, GLbitfield );
static GLenum ( APIENTRY *pClientWaitSync )( void *, GLbitfield, unsigned long long );
static void ( APIENTRY *pDeleteSync )( void * );
static cvar_t *esc_renderScale;

static void ESC_BindVao( GLuint vao )
{
	if ( esc.curVao != vao ) {
		esBindVertexArray( vao );
		esc.curVao = vao;
	}
}

static qboolean ESC_PMInit( void )
{
	GLbitfield flags = GL_MAP_WRITE_BIT | ESC_MAP_PERSISTENT | ESC_MAP_COHERENT;
	GLsizeiptr vsz = (GLsizeiptr)ESC_PM_SEGS * ESC_PM_VSEG;
	GLsizeiptr isz = (GLsizeiptr)ESC_PM_SEGS * ESC_PM_ISEG;

	// glConfig.extensions_string is not filled in yet while ESC_Init runs.
	const char *ext = (const char *)esGetString( GL_EXTENSIONS );

	if ( !ext || !strstr( ext, "GL_EXT_buffer_storage" ) ) {
		ri.Printf( PRINT_ALL, "ES3: GL_EXT_buffer_storage not available, using buffer-subdata streaming\n" );
		return qfalse;
	}
	pBufferStorage = (void ( APIENTRY * )( GLenum, GLsizeiptr, const void *, GLbitfield ))SDL_GL_GetProcAddress( "glBufferStorageEXT" );
	if ( !pBufferStorage ) {
		pBufferStorage = (void ( APIENTRY * )( GLenum, GLsizeiptr, const void *, GLbitfield ))SDL_GL_GetProcAddress( "glBufferStorage" );
	}
	pMapBufferRange = (void *( APIENTRY * )( GLenum, GLintptr, GLsizeiptr, GLbitfield ))SDL_GL_GetProcAddress( "glMapBufferRange" );
	pFenceSync = (void *( APIENTRY * )( GLenum, GLbitfield ))SDL_GL_GetProcAddress( "glFenceSync" );
	pClientWaitSync = (GLenum ( APIENTRY * )( void *, GLbitfield, unsigned long long ))SDL_GL_GetProcAddress( "glClientWaitSync" );
	pDeleteSync = (void ( APIENTRY * )( void * ))SDL_GL_GetProcAddress( "glDeleteSync" );
	if ( !pBufferStorage || !pMapBufferRange || !pFenceSync || !pClientWaitSync || !pDeleteSync ) {
		ri.Printf( PRINT_ALL, "ES3: buffer storage / sync entry points missing, using buffer-subdata streaming\n" );
		return qfalse;
	}

	while ( esGetError() != GL_NO_ERROR ) {
	}
	esGenVertexArrays( 1, &esc.pmVao );
	esGenBuffers( 1, &esc.pmVbo );
	esGenBuffers( 1, &esc.pmIbo );
	esBindVertexArray( esc.pmVao );

	esBindBuffer( GL_ARRAY_BUFFER, esc.pmVbo );
	pBufferStorage( GL_ARRAY_BUFFER, vsz, NULL, flags );
	esc.pmV = (byte *)pMapBufferRange( GL_ARRAY_BUFFER, 0, vsz, flags );

	esBindBuffer( GL_ELEMENT_ARRAY_BUFFER, esc.pmIbo );
	pBufferStorage( GL_ELEMENT_ARRAY_BUFFER, isz, NULL, flags );
	esc.pmI = (byte *)pMapBufferRange( GL_ELEMENT_ARRAY_BUFFER, 0, isz, flags );

	esBindBuffer( GL_ARRAY_BUFFER, esc.pmVbo );
	esEnableVertexAttribArray( ESC_ATTR_POS );
	esVertexAttribPointer( ESC_ATTR_POS, 3, GL_FLOAT, GL_FALSE, ESC_PM_VERT, (const void *)0 );
	esEnableVertexAttribArray( ESC_ATTR_COLOR );
	esVertexAttribPointer( ESC_ATTR_COLOR, 4, GL_UNSIGNED_BYTE, GL_TRUE, ESC_PM_VERT, (const void *)12 );
	esEnableVertexAttribArray( ESC_ATTR_TC0 );
	esVertexAttribPointer( ESC_ATTR_TC0, 2, GL_FLOAT, GL_FALSE, ESC_PM_VERT, (const void *)16 );
	esEnableVertexAttribArray( ESC_ATTR_TC1 );
	esVertexAttribPointer( ESC_ATTR_TC1, 2, GL_FLOAT, GL_FALSE, ESC_PM_VERT, (const void *)24 );

	esBindVertexArray( esc.vao );
	esc.curVao = esc.vao;
	esBindBuffer( GL_ARRAY_BUFFER, 0 );

	if ( !esc.pmV || !esc.pmI || esGetError() != GL_NO_ERROR ) {
		ri.Printf( PRINT_WARNING, "ES3: persistent buffer setup failed, using buffer-subdata streaming\n" );
		esDeleteVertexArrays( 1, &esc.pmVao );
		esDeleteBuffers( 1, &esc.pmVbo );
		esDeleteBuffers( 1, &esc.pmIbo );
		esc.pmVao = esc.pmVbo = esc.pmIbo = 0;
		esc.pmV = esc.pmI = NULL;
		return qfalse;
	}
	esc.pmSeg = 0;
	esc.pmVOff = esc.pmIOff = 0;
	return qtrue;
}

// End of frame: fence this segment, move to the next one and wait until the GPU
// has finished the frame that last used it.
static void ESC_PMAdvance( void )
{
	void *f;
	long long t0 = Perf_Micros();

	esc.pmFence[esc.pmSeg] = pFenceSync( ESC_SYNC_GPU_DONE, 0 );
	esc.pmSeg = ( esc.pmSeg + 1 ) % ESC_PM_SEGS;
	esc.pmVOff = esc.pmIOff = 0;
	f = esc.pmFence[esc.pmSeg];
	if ( f ) {
		GLenum r = pClientWaitSync( f, ESC_SYNC_FLUSH, 0 );

		if ( r == ESC_TIMEOUT_EXPIRED ) {
			pClientWaitSync( f, ESC_SYNC_FLUSH, 100000000ULL );	// 100 ms cap
		}
		pDeleteSync( f );
		esc.pmFence[esc.pmSeg] = NULL;
	}
	trPerf.fenceUs += (int)( Perf_Micros() - t0 );
}

typedef struct {
	float x, y, z;
	byte c[4];
	float s0, t0, s1, t1;
} escVert_t;

static byte ESC_F2B( float f )
{
	if ( f <= 0.0f ) return 0;
	if ( f >= 1.0f ) return 255;
	return (byte)( f * 255.0f + 0.5f );
}

// Interleaves the client arrays into the mapped buffer and draws with at most
// two GL calls. Returns qfalse for anything it does not handle (or when the
// segment is full) so the caller uses the buffer-subdata path instead.
static qboolean ESC_SubmitPM( GLenum mode, const escArray_t *pos, const escArray_t *col, const escArray_t *tc,
	int vertices, GLsizei count, GLenum itype, const void *idx )
{
	GLintptr vbytes, ibytes = 0, vabs, iabs = 0;
	unsigned int base;
	byte *vd;
	const byte *pp, *cp = NULL, *t0p = NULL, *t1p = NULL;
	int ps, cs = 0, t0s = 0, t1s = 0, i;
	qboolean colFloat = qfalse;
	byte constCol[4];
	escVert_t v;

	if ( pos->type != GL_FLOAT || pos->size < 2 || pos->size > 3 ) {
		return qfalse;
	}
	if ( col->enabled && col->ptr ) {
		if ( col->size != 4 || ( col->type != GL_UNSIGNED_BYTE && col->type != GL_FLOAT ) ) {
			return qfalse;
		}
		cp = (const byte *)col->ptr;
		colFloat = ( col->type == GL_FLOAT );
		cs = col->stride ? col->stride : ( colFloat ? 16 : 4 );
	}
	if ( tc[0].enabled && tc[0].ptr ) {
		if ( tc[0].type != GL_FLOAT || tc[0].size != 2 ) {
			return qfalse;
		}
		t0p = (const byte *)tc[0].ptr;
		t0s = tc[0].stride ? tc[0].stride : 8;
	}
	if ( tc[1].enabled && tc[1].ptr ) {
		if ( tc[1].type != GL_FLOAT || tc[1].size != 2 ) {
			return qfalse;
		}
		t1p = (const byte *)tc[1].ptr;
		t1s = tc[1].stride ? tc[1].stride : 8;
	}
	if ( idx && itype != GL_UNSIGNED_INT && itype != GL_UNSIGNED_SHORT ) {
		return qfalse;
	}

	vbytes = (GLintptr)vertices * ESC_PM_VERT;
	if ( idx ) {
		ibytes = (GLintptr)count * 4;
	}
	if ( esc.pmVOff + vbytes > ESC_PM_VSEG || esc.pmIOff + ibytes > ESC_PM_ISEG ) {
		return qfalse;
	}
	vabs = (GLintptr)esc.pmSeg * ESC_PM_VSEG + esc.pmVOff;
	base = (unsigned int)( vabs / ESC_PM_VERT );
	vd = esc.pmV + vabs;

	pp = (const byte *)pos->ptr;
	ps = pos->stride ? pos->stride : pos->size * 4;
	constCol[0] = ESC_F2B( esc.color[0] );
	constCol[1] = ESC_F2B( esc.color[1] );
	constCol[2] = ESC_F2B( esc.color[2] );
	constCol[3] = ESC_F2B( esc.color[3] );

	for ( i = 0; i < vertices; i++ ) {
		const float *p = (const float *)( pp + (size_t)i * ps );

		v.x = p[0];
		v.y = p[1];
		v.z = pos->size > 2 ? p[2] : 0.0f;
		if ( !cp ) {
			memcpy( v.c, constCol, 4 );
		} else if ( colFloat ) {
			const float *c = (const float *)( cp + (size_t)i * cs );

			v.c[0] = ESC_F2B( c[0] );
			v.c[1] = ESC_F2B( c[1] );
			v.c[2] = ESC_F2B( c[2] );
			v.c[3] = ESC_F2B( c[3] );
		} else {
			memcpy( v.c, cp + (size_t)i * cs, 4 );
		}
		if ( t0p ) {
			const float *t = (const float *)( t0p + (size_t)i * t0s );

			v.s0 = t[0];
			v.t0 = t[1];
		} else {
			v.s0 = v.t0 = 0.0f;
		}
		if ( t1p ) {
			const float *t = (const float *)( t1p + (size_t)i * t1s );

			v.s1 = t[0];
			v.t1 = t[1];
		} else {
			v.s1 = v.t1 = 0.0f;
		}
		memcpy( vd + (size_t)i * ESC_PM_VERT, &v, ESC_PM_VERT );
	}

	if ( idx ) {
		unsigned int *id;

		iabs = (GLintptr)esc.pmSeg * ESC_PM_ISEG + esc.pmIOff;
		id = (unsigned int *)( esc.pmI + iabs );
		if ( itype == GL_UNSIGNED_INT ) {
			const unsigned int *src = (const unsigned int *)idx;

			for ( i = 0; i < count; i++ ) {
				id[i] = base + src[i];
			}
		} else {
			const unsigned short *src = (const unsigned short *)idx;

			for ( i = 0; i < count; i++ ) {
				id[i] = base + src[i];
			}
		}
	}

	trPerf.uploadBytes += (int)( vbytes + ibytes );
	ESC_UploadUniforms();
	ESC_BindVao( esc.pmVao );
	if ( idx ) {
		esDrawElements( mode, count, GL_UNSIGNED_INT, (const void *)iabs );
	} else {
		esDrawArrays( mode, (GLint)base, count );
	}
	esc.pmVOff += vbytes;
	esc.pmIOff += ibytes;
	return qtrue;
}

static GLintptr ESC_StreamArray( int loc, const escArray_t *a, int vertices, GLintptr off, const float *constant )
{
	if ( !a->enabled || !a->ptr ) {
		static const float defTc[4] = { 0, 0, 0, 1 };
		esDisableVertexAttribArray( loc );
		esVertexAttrib4fv( loc, constant ? constant : defTc );
		return off;
	} else {
		int bytes = ESC_ArrayBytes( a, vertices );
		int elem = a->size * ESC_TypeSize( a->type );
		int stride = a->stride ? a->stride : elem;

		esBufferSubData( GL_ARRAY_BUFFER, off, bytes, a->ptr );
		esEnableVertexAttribArray( loc );
		esVertexAttribPointer( loc, a->size, a->type, a->type == GL_UNSIGNED_BYTE ? GL_TRUE : GL_FALSE,
			stride, (const void *)off );
		return ( off + bytes + 3 ) & ~(GLintptr)3;
	}
}

// vertices = number of vertices to stream from the array bases (max index + 1).
// idx == NULL draws vertices [0, count) with glDrawArrays.
static void ESC_SubmitImpl( GLenum mode, const escArray_t *pos, const escArray_t *col, const escArray_t *tc,
	int vertices, GLsizei count, GLenum itype, const void *idx )
{
	GLintptr total = 0, off = 0;
	int u;

	if ( !esc.ready || vertices <= 0 || count <= 0 || !pos->enabled || !pos->ptr ) {
		return;
	}
	if ( esc.pm && ESC_SubmitPM( mode, pos, col, tc, vertices, count, itype, idx ) ) {
		return;
	}

	total += ( ESC_ArrayBytes( pos, vertices ) + 3 ) & ~3;
	if ( col->enabled && col->ptr ) {
		total += ( ESC_ArrayBytes( col, vertices ) + 3 ) & ~3;
	}
	for ( u = 0; u < ESC_UNITS; u++ ) {
		if ( tc[u].enabled && tc[u].ptr ) {
			total += ( ESC_ArrayBytes( &tc[u], vertices ) + 3 ) & ~3;
		}
	}

	trPerf.uploadBytes += (int)total;

	ESC_UploadUniforms();

	ESC_BindVao( esc.vao );
	esBindBuffer( GL_ARRAY_BUFFER, esc.vbo );
	if ( !esc.ring || esc.vboOff + total > esc.vboCap ) {
		esc.vboCap = esc.ring ? ( total * 2 > ESC_VBO_MIN ? total * 2 : ESC_VBO_MIN ) : total;
		esBufferData( GL_ARRAY_BUFFER, esc.vboCap, NULL, GL_STREAM_DRAW );
		esc.vboOff = 0;
	}
	off = esc.vboOff;
	esc.vboOff += total;
	off = ESC_StreamArray( ESC_ATTR_POS, pos, vertices, off, NULL );
	off = ESC_StreamArray( ESC_ATTR_COLOR, col, vertices, off, esc.color );
	off = ESC_StreamArray( ESC_ATTR_TC0, &tc[0], vertices, off, NULL );
	off = ESC_StreamArray( ESC_ATTR_TC1, &tc[1], vertices, off, NULL );

	if ( idx ) {
		GLsizeiptr ibytes = ( (GLsizeiptr)count * ESC_TypeSize( itype ) + 3 ) & ~(GLsizeiptr)3;
		GLintptr ioff;

		esBindBuffer( GL_ELEMENT_ARRAY_BUFFER, esc.ibo );
		if ( !esc.ring || esc.iboOff + ibytes > esc.iboCap ) {
			esc.iboCap = esc.ring ? ( ibytes * 2 > ESC_IBO_MIN ? ibytes * 2 : ESC_IBO_MIN ) : ibytes;
			esBufferData( GL_ELEMENT_ARRAY_BUFFER, esc.iboCap, NULL, GL_STREAM_DRAW );
			esc.iboOff = 0;
		}
		ioff = esc.iboOff;
		esc.iboOff += ibytes;
		trPerf.uploadBytes += (int)ibytes;
		esBufferSubData( GL_ELEMENT_ARRAY_BUFFER, ioff, (GLsizeiptr)count * ESC_TypeSize( itype ), idx );
		esDrawElements( mode, count, itype, (const void *)ioff );
	} else {
		esDrawArrays( mode, 0, count );
	}
}

static void ESC_Submit( GLenum mode, const escArray_t *pos, const escArray_t *col, const escArray_t *tc,
	int vertices, GLsizei count, GLenum itype, const void *idx )
{
	trPerf.draws++;
	trPerf.verts += vertices;
	trPerf.indices += count;
	if ( trPerfDetail ) {
		long long t0 = Perf_Micros();

		ESC_SubmitImpl( mode, pos, col, tc, vertices, count, itype, idx );
		trPerf.submitUs += (int)( Perf_Micros() - t0 );
	} else {
		ESC_SubmitImpl( mode, pos, col, tc, vertices, count, itype, idx );
	}
}

static void APIENTRY esc_DrawElements( GLenum mode, GLsizei count, GLenum type, const GLvoid *indices )
{
	int i, maxIdx = 0;

	if ( count <= 0 || !indices ) {
		return;
	}
	if ( type == GL_UNSIGNED_INT ) {
		const unsigned int *p = (const unsigned int *)indices;
		for ( i = 0; i < count; i++ ) {
			if ( (int)p[i] > maxIdx ) maxIdx = (int)p[i];
		}
	} else if ( type == GL_UNSIGNED_SHORT ) {
		const unsigned short *p = (const unsigned short *)indices;
		for ( i = 0; i < count; i++ ) {
			if ( p[i] > maxIdx ) maxIdx = p[i];
		}
	} else {
		return;
	}
	trPerf.scanIdx += count;
	ESC_Submit( mode, &esc.pos, &esc.col, esc.tc, maxIdx + 1, count, type, indices );
}

static void APIENTRY esc_DrawArrays( GLenum mode, GLint first, GLsizei count )
{
	if ( first != 0 ) {
		return;
	}
	ESC_Submit( mode, &esc.pos, &esc.col, esc.tc, count, count, 0, NULL );
}

// ---------------------------------------------------------------------------
// Immediate mode
// ---------------------------------------------------------------------------

static void APIENTRY esc_Begin( GLenum mode )
{
	esc.inBegin = qtrue;
	esc.beginMode = mode;
	esc.imCount = 0;
}

static void ESC_EmitVertex( float x, float y, float z )
{
	int u;

	if ( !esc.inBegin || esc.imCount >= ESC_IM_MAX ) {
		return;
	}
	esc.imPos[esc.imCount][0] = x;
	esc.imPos[esc.imCount][1] = y;
	esc.imPos[esc.imCount][2] = z;
	memcpy( esc.imCol[esc.imCount], esc.color, sizeof( esc.color ) );
	for ( u = 0; u < ESC_UNITS; u++ ) {
		esc.imTc[u][esc.imCount][0] = esc.texCoord[u][0];
		esc.imTc[u][esc.imCount][1] = esc.texCoord[u][1];
	}
	esc.imCount++;
}

static void APIENTRY esc_End( void )
{
	escArray_t pos, col, tc[ESC_UNITS];
	GLenum mode = esc.beginMode;
	int n = esc.imCount, u;

	esc.inBegin = qfalse;
	if ( n <= 0 ) {
		return;
	}

	pos.ptr = esc.imPos; pos.size = 3; pos.type = GL_FLOAT; pos.stride = 0; pos.enabled = qtrue;
	col.ptr = esc.imCol; col.size = 4; col.type = GL_FLOAT; col.stride = 0; col.enabled = qtrue;
	for ( u = 0; u < ESC_UNITS; u++ ) {
		tc[u].ptr = esc.imTc[u]; tc[u].size = 2; tc[u].type = GL_FLOAT; tc[u].stride = 0; tc[u].enabled = qtrue;
	}

	if ( mode == GL_QUADS ) {
		int q, quads = n / 4, ni = 0;

		for ( q = 0; q < quads; q++ ) {
			esc.imIdx[ni++] = q * 4;
			esc.imIdx[ni++] = q * 4 + 1;
			esc.imIdx[ni++] = q * 4 + 2;
			esc.imIdx[ni++] = q * 4;
			esc.imIdx[ni++] = q * 4 + 2;
			esc.imIdx[ni++] = q * 4 + 3;
		}
		ESC_Submit( GL_TRIANGLES, &pos, &col, tc, n, ni, GL_UNSIGNED_SHORT, esc.imIdx );
		return;
	}
	if ( mode == GL_POLYGON ) {
		mode = GL_TRIANGLE_FAN;
	}
	ESC_Submit( mode, &pos, &col, tc, n, n, 0, NULL );
}

static void APIENTRY esc_Vertex3f( GLfloat x, GLfloat y, GLfloat z ) { ESC_EmitVertex( x, y, z ); }
static void APIENTRY esc_Vertex2f( GLfloat x, GLfloat y ) { ESC_EmitVertex( x, y, 0 ); }
static void APIENTRY esc_Vertex3fv( const GLfloat *v ) { ESC_EmitVertex( v[0], v[1], v[2] ); }

static void APIENTRY esc_TexCoord2f( GLfloat s, GLfloat t )
{
	esc.texCoord[0][0] = s;
	esc.texCoord[0][1] = t;
}

static void APIENTRY esc_TexCoord2fv( const GLfloat *v )
{
	esc.texCoord[0][0] = v[0];
	esc.texCoord[0][1] = v[1];
}

static void APIENTRY esc_MultiTexCoord2f( GLenum target, GLfloat s, GLfloat t )
{
	int u = (int)target - GL_TEXTURE0_ARB;

	if ( u >= 0 && u < ESC_UNITS ) {
		esc.texCoord[u][0] = s;
		esc.texCoord[u][1] = t;
	}
}

static void APIENTRY esc_Color4f( GLfloat r, GLfloat g, GLfloat b, GLfloat a )
{
	esc.color[0] = r; esc.color[1] = g; esc.color[2] = b; esc.color[3] = a;
}

static void APIENTRY esc_Color3f( GLfloat r, GLfloat g, GLfloat b ) { esc_Color4f( r, g, b, 1.0f ); }

static void APIENTRY esc_Color4ubv( const GLubyte *v )
{
	esc_Color4f( v[0] / 255.0f, v[1] / 255.0f, v[2] / 255.0f, v[3] / 255.0f );
}

// Emit vertex i from the current client arrays as an immediate-mode vertex
// (renderergl1's r_primitives=1/2 strip path).
static void APIENTRY esc_ArrayElement( GLint i )
{
	const byte *p;
	int stride, u;
	float save[4];

	if ( !esc.inBegin || !esc.pos.enabled || !esc.pos.ptr ) {
		return;
	}
	memcpy( save, esc.color, sizeof( save ) );
	if ( esc.col.enabled && esc.col.ptr ) {
		stride = esc.col.stride ? esc.col.stride : esc.col.size * ESC_TypeSize( esc.col.type );
		p = (const byte *)esc.col.ptr + (size_t)i * stride;
		if ( esc.col.type == GL_UNSIGNED_BYTE ) {
			esc_Color4f( p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, esc.col.size > 3 ? p[3] / 255.0f : 1.0f );
		} else {
			const float *f = (const float *)p;
			esc_Color4f( f[0], f[1], f[2], esc.col.size > 3 ? f[3] : 1.0f );
		}
	}
	for ( u = 0; u < ESC_UNITS; u++ ) {
		if ( esc.tc[u].enabled && esc.tc[u].ptr && esc.tc[u].type == GL_FLOAT ) {
			stride = esc.tc[u].stride ? esc.tc[u].stride : esc.tc[u].size * 4;
			p = (const byte *)esc.tc[u].ptr + (size_t)i * stride;
			esc.texCoord[u][0] = ( (const float *)p )[0];
			esc.texCoord[u][1] = ( (const float *)p )[1];
		}
	}
	stride = esc.pos.stride ? esc.pos.stride : esc.pos.size * 4;
	p = (const byte *)esc.pos.ptr + (size_t)i * stride;
	ESC_EmitVertex( ( (const float *)p )[0], ( (const float *)p )[1], esc.pos.size > 2 ? ( (const float *)p )[2] : 0 );
	memcpy( esc.color, save, sizeof( save ) );
}

// ---------------------------------------------------------------------------
// Client arrays
// ---------------------------------------------------------------------------

static escArray_t *ESC_ClientArray( GLenum cap )
{
	switch ( cap ) {
	case GL_VERTEX_ARRAY: return &esc.pos;
	case GL_COLOR_ARRAY: return &esc.col;
	case GL_TEXTURE_COORD_ARRAY: return &esc.tc[esc.clientUnit];
	default: return NULL;
	}
}

static void APIENTRY esc_EnableClientState( GLenum cap )
{
	escArray_t *a = ESC_ClientArray( cap );
	if ( a ) a->enabled = qtrue;
}

static void APIENTRY esc_DisableClientState( GLenum cap )
{
	escArray_t *a = ESC_ClientArray( cap );
	if ( a ) a->enabled = qfalse;
}

static void ESC_SetPointer( escArray_t *a, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr )
{
	a->size = size;
	a->type = type;
	a->stride = stride;
	a->ptr = ptr;
}

static void APIENTRY esc_VertexPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr )
{
	ESC_SetPointer( &esc.pos, size, type, stride, ptr );
}

static void APIENTRY esc_ColorPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr )
{
	ESC_SetPointer( &esc.col, size, type, stride, ptr );
}

static void APIENTRY esc_TexCoordPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr )
{
	ESC_SetPointer( &esc.tc[esc.clientUnit], size, type, stride, ptr );
}

static void APIENTRY esc_LockArrays( GLint first, GLsizei count ) { (void)first; (void)count; }
static void APIENTRY esc_UnlockArrays( void ) {}

// ---------------------------------------------------------------------------
// Matrices
// ---------------------------------------------------------------------------

static void APIENTRY esc_MatrixMode( GLenum mode )
{
	esc.cur = ( mode == GL_PROJECTION ) ? &esc.stackProj : &esc.stackMV;
}

static void APIENTRY esc_LoadIdentity( void ) { Mat_Identity( Mat_Top() ); }
static void APIENTRY esc_LoadMatrixf( const GLfloat *m ) { memcpy( Mat_Top(), m, 16 * sizeof( float ) ); }

static void APIENTRY esc_PushMatrix( void )
{
	if ( esc.cur->depth + 1 < ESC_MATRIX_DEPTH ) {
		memcpy( esc.cur->m[esc.cur->depth + 1], esc.cur->m[esc.cur->depth], 16 * sizeof( float ) );
		esc.cur->depth++;
	}
}

static void APIENTRY esc_PopMatrix( void )
{
	if ( esc.cur->depth > 0 ) {
		esc.cur->depth--;
	}
}

static void APIENTRY esc_Translatef( GLfloat x, GLfloat y, GLfloat z )
{
	float t[16];

	Mat_Identity( t );
	t[12] = x; t[13] = y; t[14] = z;
	Mat_Mul( Mat_Top(), t, Mat_Top() );
}

static void APIENTRY esc_Ortho( GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f )
{
	float o[16];

	Mat_Identity( o );
	o[0] = (float)( 2.0 / ( r - l ) );
	o[5] = (float)( 2.0 / ( t - b ) );
	o[10] = (float)( -2.0 / ( f - n ) );
	o[12] = (float)( -( r + l ) / ( r - l ) );
	o[13] = (float)( -( t + b ) / ( t - b ) );
	o[14] = (float)( -( f + n ) / ( f - n ) );
	Mat_Mul( Mat_Top(), o, Mat_Top() );
}

static void APIENTRY esc_ClipPlane( GLenum plane, const GLdouble *eq )
{
	float inv[16];
	int i, j;

	if ( plane != GL_CLIP_PLANE0 ) {
		return;
	}
	if ( !Mat_Invert( esc.stackMV.m[esc.stackMV.depth], inv ) ) {
		return;
	}
	for ( i = 0; i < 4; i++ ) {
		float s = 0;
		for ( j = 0; j < 4; j++ ) {
			s += (float)eq[j] * inv[i * 4 + j];
		}
		esc.clipEye[i] = s;
	}
}

// ---------------------------------------------------------------------------
// State that has no direct ES equivalent
// ---------------------------------------------------------------------------

static void APIENTRY esc_ActiveTexture( GLenum texture )
{
	int u = (int)texture - GL_TEXTURE0_ARB;

	if ( u >= 0 && u < ESC_UNITS ) {
		esc.unit = u;
		esActiveTexture( texture );
	}
}

static void APIENTRY esc_ClientActiveTexture( GLenum texture )
{
	int u = (int)texture - GL_TEXTURE0_ARB;

	if ( u >= 0 && u < ESC_UNITS ) {
		esc.clientUnit = u;
	}
}

static void ESC_SetCap( GLenum cap, qboolean on )
{
	switch ( cap ) {
	case GL_TEXTURE_2D:
		esc.tex2d[esc.unit] = on;
		break;
	case GL_ALPHA_TEST:
		esc.alphaTest = on;
		break;
	case GL_CLIP_PLANE0:
		esc.clipOn = on;
		break;
	case GL_BLEND:
	case GL_CULL_FACE:
	case GL_DEPTH_TEST:
	case GL_SCISSOR_TEST:
	case GL_STENCIL_TEST:
	case GL_POLYGON_OFFSET_FILL:
	case GL_DITHER:
		if ( on ) esEnable( cap ); else esDisable( cap );
		break;
	default:
		break;
	}
}

static void APIENTRY esc_Enable( GLenum cap ) { ESC_SetCap( cap, qtrue ); }
static void APIENTRY esc_Disable( GLenum cap ) { ESC_SetCap( cap, qfalse ); }

static void APIENTRY esc_AlphaFunc( GLenum func, GLclampf ref )
{
	esc.alphaFunc = func;
	esc.alphaRef = ref;
}

static void APIENTRY esc_TexEnvf( GLenum target, GLenum pname, GLfloat param )
{
	if ( target == GL_TEXTURE_ENV && pname == GL_TEXTURE_ENV_MODE ) {
		esc.texEnv[esc.unit] = (GLenum)param;
	}
}

static void APIENTRY esc_ShadeModel( GLenum mode ) { (void)mode; }
static void APIENTRY esc_PolygonMode( GLenum face, GLenum mode ) { (void)face; (void)mode; }
static void APIENTRY esc_DrawBuffer( GLenum mode ) { (void)mode; }
static void APIENTRY esc_ClearDepth( GLclampd d ) { esClearDepthf( (GLclampf)d ); }
static void APIENTRY esc_DepthRange( GLclampd n, GLclampd f ) { esDepthRangef( (GLclampf)n, (GLclampf)f ); }

static GLint ESC_WrapMode( GLint v )
{
	return v == GL_CLAMP ? GL_CLAMP_TO_EDGE : v;
}

static void APIENTRY esc_TexParameteri( GLenum target, GLenum pname, GLint param )
{
	if ( pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T ) {
		param = ESC_WrapMode( param );
	}
	esTexParameteri( target, pname, param );
}

static void APIENTRY esc_TexParameterf( GLenum target, GLenum pname, GLfloat param )
{
	if ( pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T ) {
		param = (GLfloat)ESC_WrapMode( (GLint)param );
	}
	esTexParameterf( target, pname, param );
}

// ES 3 needs a sized internal format that matches the RGBA/UNSIGNED_BYTE data
// renderergl1 always uploads; the GL 1.x luminance, 16-bit and S3TC upload-time
// compressed formats are not available.
static void APIENTRY esc_TexImage2D( GLenum target, GLint level, GLint internalFormat, GLsizei w, GLsizei h,
	GLint border, GLenum format, GLenum type, const GLvoid *pixels )
{
	if ( format == GL_RGBA && type == GL_UNSIGNED_BYTE ) {
		internalFormat = GL_RGBA8;
	}
	esTexImage2D( target, level, internalFormat, w, h, border, format, type, pixels );
}

// ES only guarantees RGBA/UNSIGNED_BYTE reads, so RGB reads convert here.
static void APIENTRY esc_ReadPixelsRaw( GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels )
{
	if ( format == GL_RGB && type == GL_UNSIGNED_BYTE ) {
		GLint align = 4;
		byte *tmp;
		int row, col, rowBytes;

		esGetIntegerv( GL_PACK_ALIGNMENT, &align );
		rowBytes = ( ( w * 3 + align - 1 ) / align ) * align;
		tmp = (byte *)ri.Hunk_AllocateTempMemory( w * h * 4 );
		esReadPixels( x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, tmp );
		for ( row = 0; row < h; row++ ) {
			const byte *src = tmp + (size_t)row * w * 4;
			byte *dst = (byte *)pixels + (size_t)row * rowBytes;
			for ( col = 0; col < w; col++ ) {
				dst[col * 3 + 0] = src[col * 4 + 0];
				dst[col * 3 + 1] = src[col * 4 + 1];
				dst[col * 3 + 2] = src[col * 4 + 2];
			}
		}
		ri.Hunk_FreeTempMemory( tmp );
		return;
	}
	esReadPixels( x, y, w, h, format, type, pixels );
}

// ---------------------------------------------------------------------------
// Render scale: the frame is drawn into an offscreen target of r_renderScale
// times the screen size and stretched to the screen at swap. Viewport and
// scissor rectangles are scaled here, so the rest of the engine keeps working in
// screen pixels.
// ---------------------------------------------------------------------------

static void APIENTRY esc_Viewport( GLint x, GLint y, GLsizei w, GLsizei h )
{
	if ( esc.scaleOn ) {
		int x0 = (int)( (long long)x * esc.sw / esc.natW );
		int y0 = (int)( (long long)y * esc.sh / esc.natH );
		int x1 = (int)( (long long)( x + w ) * esc.sw / esc.natW );
		int y1 = (int)( (long long)( y + h ) * esc.sh / esc.natH );

		x = x0; y = y0;
		w = x1 - x0; h = y1 - y0;
		if ( w < 1 ) w = 1;
		if ( h < 1 ) h = 1;
	}
	esViewport( x, y, w, h );
}

static void APIENTRY esc_Scissor( GLint x, GLint y, GLsizei w, GLsizei h )
{
	if ( esc.scaleOn ) {
		int x0 = (int)( (long long)x * esc.sw / esc.natW );
		int y0 = (int)( (long long)y * esc.sh / esc.natH );
		int x1 = (int)( (long long)( x + w ) * esc.sw / esc.natW );
		int y1 = (int)( (long long)( y + h ) * esc.sh / esc.natH );

		x = x0; y = y0;
		w = x1 - x0; h = y1 - y0;
		if ( w < 1 ) w = 1;
		if ( h < 1 ) h = 1;
	}
	esScissor( x, y, w, h );
}

static void ESC_ScaleDestroy( void )
{
	if ( esc.sFbo ) {
		esBindFramebuffer( GL_FRAMEBUFFER, 0 );
		esDeleteFramebuffers( 1, &esc.sFbo );
		esDeleteRenderbuffers( 1, &esc.sColor );
		esDeleteRenderbuffers( 1, &esc.sDepth );
		esc.sFbo = esc.sColor = esc.sDepth = 0;
	}
	esc.sw = esc.sh = 0;
}

// Called at the start of each frame; (re)builds the target when the cvar or the
// screen size changed.
static void ESC_ScaleUpdate( void )
{
	float s = esc_renderScale ? esc_renderScale->value : 1.0f;
	int w = glConfig.vidWidth, h = glConfig.vidHeight, sw, sh;

	if ( s < 0.35f ) s = 0.35f;
	if ( s > 1.0f ) s = 1.0f;
	sw = ( (int)( w * s + 0.5f ) ) & ~1;
	sh = ( (int)( h * s + 0.5f ) ) & ~1;

	if ( s >= 0.99f || sw < 64 || sh < 64 ) {
		esc.scaleWanted = qfalse;
		return;
	}
	if ( esc.sFbo && esc.sw == sw && esc.sh == sh && esc.natW == w && esc.natH == h ) {
		esc.scaleWanted = qtrue;
		return;
	}

	ESC_ScaleDestroy();
	esGenFramebuffers( 1, &esc.sFbo );
	esGenRenderbuffers( 1, &esc.sColor );
	esGenRenderbuffers( 1, &esc.sDepth );
	esBindRenderbuffer( GL_RENDERBUFFER, esc.sColor );
	esRenderbufferStorage( GL_RENDERBUFFER, GL_RGBA8, sw, sh );
	esBindRenderbuffer( GL_RENDERBUFFER, esc.sDepth );
	esRenderbufferStorage( GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, sw, sh );
	esBindRenderbuffer( GL_RENDERBUFFER, 0 );
	esBindFramebuffer( GL_FRAMEBUFFER, esc.sFbo );
	esFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, esc.sColor );
	esFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, esc.sDepth );
	if ( esCheckFramebufferStatus( GL_FRAMEBUFFER ) != GL_FRAMEBUFFER_COMPLETE ) {
		ri.Printf( PRINT_WARNING, "ES3: render scale target %dx%d is incomplete; scale disabled\n", sw, sh );
		ESC_ScaleDestroy();
		esc.scaleWanted = qfalse;
		if ( esc_renderScale ) {
			ri.Cvar_Set( "r_renderScale", "1" );
		}
		return;
	}
	esBindFramebuffer( GL_FRAMEBUFFER, 0 );
	esc.sw = sw; esc.sh = sh;
	esc.natW = w; esc.natH = h;
	esc.scale = s;
	esc.scaleWanted = qtrue;
	ri.Printf( PRINT_ALL, "ES3: render scale %.2f -> %dx%d (screen %dx%d)\n", s, sw, sh, w, h );
}

static void ESC_ScaleResolve( void )
{
	GLboolean sc = GL_FALSE;

	esGetBooleanv( GL_SCISSOR_TEST, &sc );
	if ( sc ) {
		esDisable( GL_SCISSOR_TEST );
	}
	esBindFramebuffer( GL_READ_FRAMEBUFFER, esc.sFbo );
	esBindFramebuffer( GL_DRAW_FRAMEBUFFER, 0 );
	esBlitFramebuffer( 0, 0, esc.sw, esc.sh, 0, 0, esc.natW, esc.natH, GL_COLOR_BUFFER_BIT, GL_LINEAR );
	if ( sc ) {
		esEnable( GL_SCISSOR_TEST );
	}
}

static void APIENTRY esc_ReadPixels( GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels )
{
	// ES has no depth readback; report "far" instead of raising GL errors and
	// handing back uninitialised memory (flare visibility tests use this).
	if ( format == GL_DEPTH_COMPONENT ) {
		if ( type == GL_FLOAT && pixels ) {
			*(float *)pixels = 1.0f;
		}
		return;
	}
	if ( esc.scaleOn ) {
		// Screen-sized reads (screenshots, save thumbnails) want the final image:
		// stretch the frame so far to the screen and read that.
		ESC_ScaleResolve();
		esBindFramebuffer( GL_FRAMEBUFFER, 0 );
		esc_ReadPixelsRaw( x, y, w, h, format, type, pixels );
		esBindFramebuffer( GL_FRAMEBUFFER, esc.sFbo );
		return;
	}
	esc_ReadPixelsRaw( x, y, w, h, format, type, pixels );
}

void ESC_BeginFrame( void )
{
	if ( !esc.ready ) {
		return;
	}
	ESC_ScaleUpdate();
	if ( esc.scaleWanted ) {
		esBindFramebuffer( GL_FRAMEBUFFER, esc.sFbo );
		esc.scaleOn = qtrue;
	} else {
		if ( esc.scaleOn ) {
			esBindFramebuffer( GL_FRAMEBUFFER, 0 );
		}
		esc.scaleOn = qfalse;
	}
}

void ESC_EndFrame( void )
{
	if ( !esc.ready ) {
		return;
	}
	if ( esc.scaleOn ) {
		long long t0 = Perf_Micros();

		ESC_ScaleResolve();
		esBindFramebuffer( GL_FRAMEBUFFER, 0 );
		esc.scaleOn = qfalse;
		trPerf.scaleUs += (int)( Perf_Micros() - t0 );
	}
	if ( esc.pm ) {
		ESC_PMAdvance();
	}
}

// ---------------------------------------------------------------------------
// Init / shutdown
// ---------------------------------------------------------------------------

static void ESC_ParseVersion( void )
{
	const char *v = (const char *)esGetString( GL_VERSION );
	int major = 0, minor = 0;

	// "OpenGL ES 3.2 NVIDIA ..."
	if ( v ) {
		const char *p = strstr( v, "ES " );
		if ( p ) {
			sscanf( p + 3, "%d.%d", &major, &minor );
		}
	}
	qglesMajorVersion = major;
	qglesMinorVersion = minor;
	qglMajorVersion = major;
	qglMinorVersion = minor;
}

qboolean ESC_Init( void )
{
	int i;

	memset( &esc, 0, sizeof( esc ) );
	esc_missingCount = 0;

#define GLE( ret, name, ... ) ESC_Load( (void **)&es##name, "gl" #name );
	QGL_1_1_PROCS;
	QGL_1_3_PROCS;
	QGL_1_5_PROCS;
	QGL_2_0_PROCS;
	QGL_3_0_PROCS;
	QGL_ES_1_1_PROCS;
	QGL_ARB_framebuffer_object_PROCS;
	QGL_ARB_vertex_array_object_PROCS;
#undef GLE

	if ( esc_missingCount ) {
		ri.Printf( PRINT_WARNING, "ES3: missing core entry point(s):" );
		for ( i = 0; i < esc_missingCount; i++ ) {
			ri.Printf( PRINT_WARNING, " gl%s", esc_missing[i] );
		}
		ri.Printf( PRINT_WARNING, "\n" );
		return qfalse;
	}

	ESC_ParseVersion();
	if ( !QGLES_VERSION_ATLEAST( 3, 0 ) ) {
		ri.Printf( PRINT_WARNING, "ES3: OpenGL ES 3.0 or newer is required (reported %d.%d)\n",
			qglesMajorVersion, qglesMinorVersion );
		return qfalse;
	}

	Mat_Identity( esc.stackMV.m[0] );
	Mat_Identity( esc.stackProj.m[0] );
	esc.cur = &esc.stackMV;
	esc.color[0] = esc.color[1] = esc.color[2] = esc.color[3] = 1.0f;
	for ( i = 0; i < ESC_UNITS; i++ ) {
		esc.texEnv[i] = GL_MODULATE;
	}
	esc.alphaFunc = GL_ALWAYS;

	if ( !ESC_BuildProgram() ) {
		return qfalse;
	}
	esGenVertexArrays( 1, &esc.vao );
	esGenBuffers( 1, &esc.vbo );
	esGenBuffers( 1, &esc.ibo );
	esBindVertexArray( esc.vao );
	esc.curVao = esc.vao;

	// Straight ES entry points.
#define QGL_DIRECT( name ) qgl##name = es##name
	QGL_DIRECT( BindTexture );
	QGL_DIRECT( BlendFunc );
	QGL_DIRECT( ClearColor );
	QGL_DIRECT( Clear );
	QGL_DIRECT( ClearStencil );
	QGL_DIRECT( ColorMask );
	QGL_DIRECT( CopyTexSubImage2D );
	QGL_DIRECT( CullFace );
	QGL_DIRECT( DeleteTextures );
	QGL_DIRECT( DepthFunc );
	QGL_DIRECT( DepthMask );
	QGL_DIRECT( Finish );
	QGL_DIRECT( Flush );
	QGL_DIRECT( GenTextures );
	QGL_DIRECT( GetBooleanv );
	QGL_DIRECT( GetError );
	QGL_DIRECT( GetIntegerv );
	QGL_DIRECT( GetString );
	QGL_DIRECT( LineWidth );
	QGL_DIRECT( PolygonOffset );
	QGL_DIRECT( StencilFunc );
	QGL_DIRECT( StencilMask );
	QGL_DIRECT( StencilOp );
	QGL_DIRECT( TexSubImage2D );
	QGL_DIRECT( GetStringi );
#undef QGL_DIRECT

	// Emulated / adapted.
	qglDrawElements = esc_DrawElements;
	qglDrawArrays = esc_DrawArrays;
	qglEnable = esc_Enable;
	qglDisable = esc_Disable;
	qglTexParameterf = esc_TexParameterf;
	qglTexParameteri = esc_TexParameteri;
	qglTexImage2D = esc_TexImage2D;
	qglReadPixels = esc_ReadPixels;
	qglViewport = esc_Viewport;
	qglScissor = esc_Scissor;

	qglAlphaFunc = esc_AlphaFunc;
	qglColor4f = esc_Color4f;
	qglColorPointer = esc_ColorPointer;
	qglDisableClientState = esc_DisableClientState;
	qglEnableClientState = esc_EnableClientState;
	qglLoadIdentity = esc_LoadIdentity;
	qglLoadMatrixf = esc_LoadMatrixf;
	qglMatrixMode = esc_MatrixMode;
	qglPopMatrix = esc_PopMatrix;
	qglPushMatrix = esc_PushMatrix;
	qglShadeModel = esc_ShadeModel;
	qglTexCoordPointer = esc_TexCoordPointer;
	qglTexEnvf = esc_TexEnvf;
	qglTranslatef = esc_Translatef;
	qglVertexPointer = esc_VertexPointer;

	qglClearDepth = esc_ClearDepth;
	qglDepthRange = esc_DepthRange;
	qglDrawBuffer = esc_DrawBuffer;
	qglPolygonMode = esc_PolygonMode;

	qglArrayElement = esc_ArrayElement;
	qglBegin = esc_Begin;
	qglClipPlane = esc_ClipPlane;
	qglColor3f = esc_Color3f;
	qglColor4ubv = esc_Color4ubv;
	qglEnd = esc_End;
	qglOrtho = esc_Ortho;
	qglTexCoord2f = esc_TexCoord2f;
	qglTexCoord2fv = esc_TexCoord2fv;
	qglVertex2f = esc_Vertex2f;
	qglVertex3f = esc_Vertex3f;
	qglVertex3fv = esc_Vertex3fv;
	qglFrustum = NULL;

	// Multitexture and compiled arrays are always provided; GLimp decides
	// whether to expose them according to the r_ext_* cvars.
	qglActiveTextureARB = esc_ActiveTexture;
	qglClientActiveTextureARB = esc_ClientActiveTexture;
	qglMultiTexCoord2fARB = esc_MultiTexCoord2f;
	qglLockArraysEXT = esc_LockArrays;
	qglUnlockArraysEXT = esc_UnlockArrays;

	esc.ready = qtrue;
	// r_esStream: 0 orphan both buffers every draw (old default), 1 ring buffers with
	// glBufferSubData, 2 persistently mapped interleaved buffers (needs
	// GL_EXT_buffer_storage; falls back to 1). The old r_esRing cvar is not read.
	{
		int mode = ri.Cvar_Get( "r_esStream", "2", CVAR_ARCHIVE | CVAR_LATCH )->integer;

		esc.ring = mode >= 1 ? qtrue : qfalse;
		esc.pm = ( mode >= 2 && ESC_PMInit() ) ? qtrue : qfalse;
		ri.Printf( PRINT_ALL, "ES3: vertex streaming mode %d (requested %d)\n", esc.pm ? 2 : ( esc.ring ? 1 : 0 ), mode );
	}
	esc_renderScale = ri.Cvar_Get( "r_renderScale", "1", CVAR_ARCHIVE );
	esc.invalidateFb = (void ( APIENTRY * )( GLenum, GLsizei, const GLenum * ))SDL_GL_GetProcAddress( "glInvalidateFramebuffer" );
	return qtrue;
}

// The default framebuffer's depth/stencil are undefined after the swap, so tell
// the driver it need not preserve them. Called just before the swap.
void ESC_InvalidateDepthStencil( void )
{
	static const GLenum att[2] = { 0x1801 /* GL_DEPTH */, 0x1802 /* GL_STENCIL */ };

	if ( esc.ready && esc.invalidateFb ) {
		esc.invalidateFb( GL_FRAMEBUFFER, 2, att );
	}
}

void ESC_Shutdown( void )
{
	if ( esc.ready ) {
		ESC_ScaleDestroy();
		if ( esc.pm ) {
			int i;

			for ( i = 0; i < ESC_PM_SEGS; i++ ) {
				if ( esc.pmFence[i] ) {
					pDeleteSync( esc.pmFence[i] );
					esc.pmFence[i] = NULL;
				}
			}
			esDeleteBuffers( 1, &esc.pmVbo );
			esDeleteBuffers( 1, &esc.pmIbo );
			esDeleteVertexArrays( 1, &esc.pmVao );
			esc.pm = qfalse;
		}
		esBindVertexArray( 0 );
		esBindBuffer( GL_ARRAY_BUFFER, 0 );
		esBindBuffer( GL_ELEMENT_ARRAY_BUFFER, 0 );
		esUseProgram( 0 );
		esDeleteBuffers( 1, &esc.vbo );
		esDeleteBuffers( 1, &esc.ibo );
		esDeleteVertexArrays( 1, &esc.vao );
		esDeleteProgram( esc.program );
	}
	esc.ready = qfalse;
}
