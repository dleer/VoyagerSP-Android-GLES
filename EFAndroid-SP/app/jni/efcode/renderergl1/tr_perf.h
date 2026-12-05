/*
 * tr_perf.h - renderer-side counters for the perflog (qcommon/perflog.c).
 * Accumulated here, fetched and cleared once per Com_Frame through
 * refexport_t.GetPerfStats. See docs/perf-logging.md.
 */
#ifndef TR_PERF_H
#define TR_PERF_H

#include "../qcommon/perflog.h"

extern perfRenderStats_t trPerf;
extern int trPerfDetail;	/* r_perfDetail: time every compat-layer submit (adds overhead) */

void TRPerf_Init( void );
void TRPerf_GpuBegin( void );
void TRPerf_GpuEnd( void );
void RE_GetPerfStats( perfRenderStats_t *out );

#endif
