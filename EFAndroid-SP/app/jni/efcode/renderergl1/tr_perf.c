/*
 * tr_perf.c - GPU timer queries and stats hand-off for the perflog.
 *
 * GL_EXT_disjoint_timer_query is present on the Shield Tablet (OpenGL ES log).
 * One GL_TIME_ELAPSED query brackets the GL work of each frame, from the
 * draw-buffer command to just before the buffer swap. Results arrive 1-3
 * frames later; they are summed into trPerf as they complete.
 */
#include "tr_local.h"
#include "tr_perf.h"

#include <SDL.h>
#include <string.h>

perfRenderStats_t trPerf;
int trPerfDetail;

#ifndef GL_TIME_ELAPSED_EXT
#define GL_TIME_ELAPSED_EXT				0x88BF
#endif
#ifndef GL_QUERY_RESULT_EXT
#define GL_QUERY_RESULT_EXT				0x8866
#endif
#ifndef GL_QUERY_RESULT_AVAILABLE_EXT
#define GL_QUERY_RESULT_AVAILABLE_EXT	0x8867
#endif
#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT				0x8FBB
#endif

#define GPUQ 8

static void ( APIENTRY *pGenQueries )( GLsizei, GLuint * );
static void ( APIENTRY *pBeginQuery )( GLenum, GLuint );
static void ( APIENTRY *pEndQuery )( GLenum );
static void ( APIENTRY *pGetQueryObjectuiv )( GLuint, GLenum, GLuint * );
static void ( APIENTRY *pGetQueryObjectui64v )( GLuint, GLenum, unsigned long long * );
static void ( APIENTRY *pGetIntegerv )( GLenum, GLint * );

static cvar_t *r_perfDetail;
static cvar_t *perfLog;		/* com_perflog, registered by the engine; 0 = off */
static GLuint qid[GPUQ];
static int qhead, qtail, qcount;
static qboolean gpuOk, gpuActive;

static void *TRPerf_Proc( const char *ext, const char *core )
{
	void *p = SDL_GL_GetProcAddress( ext );

	return p ? p : SDL_GL_GetProcAddress( core );
}

void TRPerf_Init( void )
{
	r_perfDetail = ri.Cvar_Get( "r_perfDetail", "0", CVAR_ARCHIVE );
	perfLog = ri.Cvar_Get( "com_perflog", "2", CVAR_ARCHIVE );
	gpuOk = qfalse;

	if ( !strstr( glConfig.extensions_string, "GL_EXT_disjoint_timer_query" ) ) {
		ri.Printf( PRINT_ALL, "PERF: GL_EXT_disjoint_timer_query not available; no GPU times\n" );
		return;
	}
	pGenQueries = TRPerf_Proc( "glGenQueriesEXT", "glGenQueries" );
	pBeginQuery = TRPerf_Proc( "glBeginQueryEXT", "glBeginQuery" );
	pEndQuery = TRPerf_Proc( "glEndQueryEXT", "glEndQuery" );
	pGetQueryObjectuiv = TRPerf_Proc( "glGetQueryObjectuivEXT", "glGetQueryObjectuiv" );
	pGetQueryObjectui64v = SDL_GL_GetProcAddress( "glGetQueryObjectui64vEXT" );
	pGetIntegerv = SDL_GL_GetProcAddress( "glGetIntegerv" );
	if ( !pGenQueries || !pBeginQuery || !pEndQuery || !pGetQueryObjectuiv || !pGetQueryObjectui64v || !pGetIntegerv ) {
		ri.Printf( PRINT_ALL, "PERF: timer query entry points missing; no GPU times\n" );
		return;
	}
	pGenQueries( GPUQ, qid );
	qhead = qtail = qcount = 0;
	gpuActive = qfalse;
	gpuOk = qtrue;
	ri.Printf( PRINT_ALL, "PERF: GPU timer queries enabled\n" );
}

static void TRPerf_Poll( void )
{
	GLint disjoint = 0;

	if ( qcount > 0 ) {
		pGetIntegerv( GL_GPU_DISJOINT_EXT, &disjoint );	/* also clears the flag */
	}
	while ( qcount > 0 ) {
		GLuint avail = 0;
		unsigned long long ns = 0;

		pGetQueryObjectuiv( qid[qtail], GL_QUERY_RESULT_AVAILABLE_EXT, &avail );
		if ( !avail ) {
			break;
		}
		pGetQueryObjectui64v( qid[qtail], GL_QUERY_RESULT_EXT, &ns );
		if ( !disjoint ) {
			trPerf.gpuUs += (int)( ns / 1000 );
			trPerf.gpuCount++;
		}
		qtail = ( qtail + 1 ) % GPUQ;
		qcount--;
	}
}

void TRPerf_GpuBegin( void )
{
	if ( !gpuOk || !perfLog || perfLog->integer <= 0 || gpuActive ) {
		return;
	}
	if ( qcount >= GPUQ ) {
		TRPerf_Poll();
		if ( qcount >= GPUQ ) {
			return;		/* results not back yet; skip this frame */
		}
	}
	pBeginQuery( GL_TIME_ELAPSED_EXT, qid[qhead] );
	gpuActive = qtrue;
}

void TRPerf_GpuEnd( void )
{
	if ( !gpuActive ) {
		return;
	}
	pEndQuery( GL_TIME_ELAPSED_EXT );
	gpuActive = qfalse;
	qhead = ( qhead + 1 ) % GPUQ;
	qcount++;
	TRPerf_Poll();
}

void RE_GetPerfStats( perfRenderStats_t *out )
{
	*out = trPerf;
	memset( &trPerf, 0, sizeof( trPerf ) );
	trPerfDetail = ( perfLog && perfLog->integer > 0 && r_perfDetail && r_perfDetail->integer ) ? 1 : 0;
}
