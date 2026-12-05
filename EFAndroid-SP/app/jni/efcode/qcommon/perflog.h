/*
 * perflog.h - frame-time instrumentation for VoyagerSP on the Shield Tablet.
 *
 * Plain C, no engine dependencies, so it can be included from the engine, the
 * renderer module (renderergl1) and the C++ SP bridge. See docs/perf-logging.md.
 *
 * All times are microseconds from CLOCK_MONOTONIC.
 */
#ifndef PERFLOG_H
#define PERFLOG_H

#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Timed sections of a frame. Sections can nest, so values are INCLUSIVE:
 *   PERF_SERVER and PERF_CLIENT are whole SV_Frame / CL_Frame calls.
 *   PERF_SCREEN is SCR_UpdateScreen (includes cgame, the renderer front end and
 *     back end, and the buffer swap) and is part of PERF_CLIENT.
 *   PERF_SIMTICK, PERF_SNAPSHOT and PERF_CGDRAW run inside SP_DrawFrame, so they
 *     are part of PERF_SCREEN.
 */
typedef enum {
	PERF_WAIT,		/* com_maxfps sleep loop at the top of Com_Frame */
	PERF_EVENTS,	/* input, event loop, command buffer */
	PERF_SERVER,	/* SV_Frame */
	PERF_CLIENT,	/* CL_Frame */
	PERF_SCREEN,	/* SCR_UpdateScreen */
	PERF_SOUND,		/* S_Update */
	PERF_SIMTICK,	/* SP game: ClientThink + RunFrame (20 Hz ticks) */
	PERF_SNAPSHOT,	/* SP game: BuildSnapshot */
	PERF_CGDRAW,	/* SP cgame: CG_DRAW_ACTIVE_FRAME (includes RenderScene) */
	PERF_NUM
} perfPhase_t;

typedef enum {
	PERFC_SIMTICKS,	/* 20 Hz sim ticks run this frame */
	PERFC_NUM
} perfCounter_t;

/* Filled by the renderer module and fetched once per Com_Frame (the renderer
 * clears its accumulators on each fetch). Sums over the render frames since the
 * previous fetch; "frames" says how many that was (normally 1). */
typedef struct {
	int frames;
	int frontUs;		/* RE_RenderScene: culling, surface sorting, entities */
	int backUs;			/* RB_ExecuteRenderCommands: all GL submission (includes swapUs) */
	int swapUs;			/* GLimp_EndFrame: eglSwapBuffers, blocks on vsync/buffer queue */
	int gpuUs;			/* sum of GPU time of timer queries that completed (lags 1-3 frames) */
	int gpuCount;		/* how many queries gpuUs sums over (0 = none completed / unsupported) */
	int draws;			/* draw calls issued by the GLES compat layer */
	int verts;			/* vertices streamed */
	int indices;		/* indices submitted */
	int uploadBytes;	/* bytes copied into the streaming VBO/IBO */
	int scanIdx;		/* indices scanned on the CPU to find the max index */
	int submitUs;		/* time inside the compat-layer submit (only when r_perfDetail 1) */
	int surfs;			/* backEnd.pc.c_surfaces */
	int shaders;		/* backEnd.pc.c_shaders */
	int surfUs;			/* RC_DRAW_SURFS: all 3D drawing (contains tessUs, flareUs, clearUs) */
	int twoDUs;			/* RC_STRETCH_PIC + RC_SET_COLOR: 2D / UI drawing */
	int flareUs;		/* RB_RenderFlares */
	int tessUs;			/* RB_EndSurface: shader stage CPU work + draws (only with r_perfDetail 1) */
	int clearUs;		/* the per-view glClear */
	int fenceUs;		/* waiting for the GPU to release a streaming-buffer segment */
	int scaleUs;		/* CPU time issuing the render-scale stretch */
	/* r_perfDetail 1 only: where tessUs goes (iterator totals include submit) */
	int itGenUs;		/* RB_StageIteratorGeneric */
	int itLmUs;			/* RB_StageIteratorLightmappedMultitexture */
	int itVlUs;			/* RB_StageIteratorVertexLitTexture */
	int deformUs;		/* RB_DeformTessGeometry */
	int colorUs;		/* ComputeColors */
	int tcUs;			/* ComputeTexCoords */
	int stateUs;		/* texture bind + GL_State in single-texture stages */
	int mtUs;			/* DrawMultitextured (includes submit) */
	int dlightUs;		/* ProjectDlightTexture (includes its draws) */
	int fogUs;			/* RB_FogPass (includes its draws) */
	int stages;			/* shader stages drawn */
	int rgbUs[12];		/* ComputeColors time by rgbGen (colorGen_t order, r_perfDetail 1) */
	int alphaUs[10];	/* ... by alphaGen (alphaGen_t order) */
	int fogAdjUs;		/* ... fog colour adjustment */
} perfRenderStats_t;

extern int perf_level;	/* com_perflog: 0 off, 1 logcat summaries, 2 summaries + CSV files */

static inline long long Perf_Micros( void )
{
	struct timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

void Perf_Init( void );
void Perf_Shutdown( void );
void Perf_Begin( int phase );
void Perf_End( int phase );
void Perf_Count( int counter, int n );
void Perf_FrameEnd( void );

#ifdef __cplusplus
}
#endif

#endif
