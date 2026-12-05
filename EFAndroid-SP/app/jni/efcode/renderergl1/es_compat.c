/*
OpenGL ES 3.2 compatibility layer for the fixed-function renderergl1 front end.
See es_compat.h.
*/
#include "es_compat.h"
#include "etc2_encode.h"

#include <SDL.h>
#include <limits.h>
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
	qboolean	attribEnabled[4];
	void		( APIENTRY *invalidateFb )( GLenum, GLsizei, const GLenum * );

	// Persistent streaming buffers: draws append at *Off; the buffer is
	// orphaned only when full instead of once per draw.
	GLsizeiptr	vboCap, iboCap;
	GLintptr	vboOff, iboOff;
	qboolean	ring;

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

static GLintptr ESC_StreamArray( int loc, const escArray_t *a, int vertices, GLintptr off, const float *constant )
{
	if ( !a->enabled || !a->ptr ) {
		static const float defTc[4] = { 0, 0, 0, 1 };
		if ( esc.attribEnabled[loc] ) {
			esDisableVertexAttribArray( loc );
			esc.attribEnabled[loc] = qfalse;
		}
		esVertexAttrib4fv( loc, constant ? constant : defTc );
		return off;
	} else {
		int bytes = ESC_ArrayBytes( a, vertices );
		int elem = a->size * ESC_TypeSize( a->type );
		int stride = a->stride ? a->stride : elem;

		esBufferSubData( GL_ARRAY_BUFFER, off, bytes, a->ptr );
		if ( !esc.attribEnabled[loc] ) {
			esEnableVertexAttribArray( loc );
			esc.attribEnabled[loc] = qtrue;
		}
		esVertexAttribPointer( loc, a->size, a->type, a->type == GL_UNSIGNED_BYTE ? GL_TRUE : GL_FALSE,
			stride, (const void *)off );
		return ( off + bytes + 3 ) & ~(GLintptr)3;
	}
}

// vertices = number of vertices to stream from the array bases (max index + 1).
// idx == NULL draws vertices [0, count) with glDrawArrays.
static void ESC_Submit( GLenum mode, const escArray_t *pos, const escArray_t *col, const escArray_t *tc,
	int vertices, GLsizei count, GLenum itype, const void *idx )
{
	static const escArray_t disabled = { 0 };
	const escArray_t *activeTc[ESC_UNITS];
	GLintptr total = 0, off = 0;
	int u;

	if ( !esc.ready || vertices <= 0 || count <= 0 || !pos->enabled || !pos->ptr ) {
		return;
	}

	total += ( ESC_ArrayBytes( pos, vertices ) + 3 ) & ~3;
	if ( col->enabled && col->ptr ) {
		total += ( ESC_ArrayBytes( col, vertices ) + 3 ) & ~3;
	}
	for ( u = 0; u < ESC_UNITS; u++ ) {
		activeTc[u] = esc.tex2d[u] ? &tc[u] : &disabled;
		if ( activeTc[u]->enabled && activeTc[u]->ptr ) {
			total += ( ESC_ArrayBytes( activeTc[u], vertices ) + 3 ) & ~3;
		}
	}

	ESC_UploadUniforms();

	esBindVertexArray( esc.vao );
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
	off = ESC_StreamArray( ESC_ATTR_TC0, activeTc[0], vertices, off, NULL );
	off = ESC_StreamArray( ESC_ATTR_TC1, activeTc[1], vertices, off, NULL );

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
		esBufferSubData( GL_ELEMENT_ARRAY_BUFFER, ioff, (GLsizeiptr)count * ESC_TypeSize( itype ), idx );
		esDrawElements( mode, count, itype, (const void *)ioff );
	} else {
		esDrawArrays( mode, 0, count );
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

static void ESC_ReportPendingErrors( void )
{
	int i;
	GLenum error;

	for ( i = 0; i < 16; i++ ) {
		error = esGetError();
		if ( error == GL_NO_ERROR ) return;
		ri.Printf( PRINT_WARNING, "ES3: pending GL error 0x%x before ETC2 upload\n", error );
	}
	ri.Error( ERR_FATAL, "ES3: too many pending GL errors before ETC2 upload" );
}

static void APIENTRY esc_TexImage2D( GLenum target, GLint level, GLint internalFormat, GLsizei w, GLsizei h,
	GLint border, GLenum format, GLenum type, const GLvoid *pixels )
{
	if ( internalFormat == GL_COMPRESSED_RGB8_ETC2 || internalFormat == GL_COMPRESSED_RGBA8_ETC2_EAC ) {
		int alpha = internalFormat == GL_COMPRESSED_RGBA8_ETC2_EAC;
		size_t bytes = ETC2_EncodedSize( w, h, alpha );
		byte *compressed;
		GLenum error;

		if ( target != GL_TEXTURE_2D || border != 0 || format != GL_RGBA ||
			type != GL_UNSIGNED_BYTE || !pixels || !bytes || bytes > INT_MAX ) {
			ri.Error( ERR_FATAL, "ETC2: invalid texture upload at level %d", level );
			return;
		}
		compressed = ri.Hunk_AllocateTempMemory( (int)bytes );
		if ( !compressed ) {
			ri.Error( ERR_FATAL, "ETC2: could not allocate %d bytes", (int)bytes );
			return;
		}
		if ( !ETC2_Encode( pixels, w, h, alpha, compressed, bytes ) ) {
			ri.Hunk_FreeTempMemory( compressed );
			ri.Error( ERR_FATAL, "ETC2: failed to encode %dx%d texture", w, h );
			return;
		}
		ESC_ReportPendingErrors();
		esCompressedTexImage2D( target, level, internalFormat, w, h, border, (GLsizei)bytes, compressed );
		ri.Hunk_FreeTempMemory( compressed );
		error = esGetError();
		if ( error != GL_NO_ERROR ) {
			ri.Error( ERR_FATAL, "ETC2: upload failed at level %d (GL error 0x%x)", level, error );
		}
		return;
	}
	if ( format == GL_RGBA && type == GL_UNSIGNED_BYTE ) {
		internalFormat = GL_RGBA8;
	}
	esTexImage2D( target, level, internalFormat, w, h, border, format, type, pixels );
}

qboolean ESC_HasETC2( void )
{
	static const byte block[16] = { 0 };
	GLint previousTexture = 0;
	GLuint texture = 0;
	GLenum rgbError, rgbaError;

	ESC_ReportPendingErrors();
	esGetIntegerv( GL_TEXTURE_BINDING_2D, &previousTexture );
	esGenTextures( 1, &texture );
	esBindTexture( GL_TEXTURE_2D, texture );
	esCompressedTexImage2D( GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB8_ETC2, 4, 4, 0, 8, block );
	rgbError = esGetError();
	esCompressedTexImage2D( GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA8_ETC2_EAC, 4, 4, 0, 16, block );
	rgbaError = esGetError();
	esBindTexture( GL_TEXTURE_2D, (GLuint)previousTexture );
	esDeleteTextures( 1, &texture );
	return rgbError == GL_NO_ERROR && rgbaError == GL_NO_ERROR;
}

// ES only guarantees RGBA/UNSIGNED_BYTE reads, so RGB reads convert here.
static void APIENTRY esc_ReadPixels( GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels )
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
	QGL_DIRECT( Scissor );
	QGL_DIRECT( StencilFunc );
	QGL_DIRECT( StencilMask );
	QGL_DIRECT( StencilOp );
	QGL_DIRECT( TexSubImage2D );
	QGL_DIRECT( Viewport );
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
	// Off by default until verified on the device; r_esRing 1 enables ring streaming.
	esc.ring = ri.Cvar_Get( "r_esRing", "0", CVAR_ARCHIVE | CVAR_LATCH )->integer ? qtrue : qfalse;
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
