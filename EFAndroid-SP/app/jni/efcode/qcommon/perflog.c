/*
 * perflog.c - frame-time instrumentation. See docs/perf-logging.md.
 *
 * Per frame: a row in frames_<stamp>.csv (inclusive section times, render stats).
 * Once a second: a row in sys_<stamp>.csv (CPU/GPU clocks, temperatures, map,
 * player position). Every com_perflogInterval seconds: a one-line summary to the
 * console and logcat (tag VoyagerSP).
 *
 * File output goes through a writer thread so storage latency never lands in a
 * frame. Cost per frame is two clock reads per section plus one snprintf.
 */
#include "q_shared.h"
#include "qcommon.h"
#include "perflog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

int perf_level;

static cvar_t *com_perflog;
static cvar_t *com_perflogInterval;

#ifndef DEDICATED
extern void CL_GetRenderPerfStats( perfRenderStats_t *out );
#endif
extern int SP_PerfInfo( float *org, char *map, int mapSize );

/* ------------------------------------------------------------------------- */
/* output channels + writer thread                                           */
/* ------------------------------------------------------------------------- */

#define CHAN_CAP ( 96 * 1024 )

typedef struct {
	FILE	*fp;
	char	*buf[2];
	int		len[2];
	int		fill;		/* buffer the main thread appends to */
	int		queued;		/* buffer owned by the writer, or -1 */
	int		dropped;
} perfChan_t;

static perfChan_t chFrames, chSys;
static pthread_t perfThread;
static pthread_mutex_t perfMtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t perfCv = PTHREAD_COND_INITIALIZER;
static int perfThreadOn, perfQuit;

static void *Perf_WriterMain( void *arg )
{
	perfChan_t *chans[2];
	int i;

	(void)arg;
	chans[0] = &chFrames;
	chans[1] = &chSys;

	pthread_mutex_lock( &perfMtx );
	for ( ;; ) {
		int work = 0;

		for ( i = 0; i < 2; i++ ) {
			perfChan_t *c = chans[i];

			if ( c->queued >= 0 ) {
				int q = c->queued;

				work = 1;
				pthread_mutex_unlock( &perfMtx );
				fwrite( c->buf[q], 1, c->len[q], c->fp );
				fflush( c->fp );
				pthread_mutex_lock( &perfMtx );
				c->len[q] = 0;
				c->queued = -1;
			}
		}
		if ( !work ) {
			if ( perfQuit ) {
				break;
			}
			pthread_cond_wait( &perfCv, &perfMtx );
		}
	}
	pthread_mutex_unlock( &perfMtx );
	return NULL;
}

static void Chan_Handoff( perfChan_t *c )
{
	pthread_mutex_lock( &perfMtx );
	if ( c->fp && c->queued < 0 && c->len[c->fill] > 0 ) {
		c->queued = c->fill;
		c->fill ^= 1;
		c->len[c->fill] = 0;
		pthread_cond_signal( &perfCv );
	}
	pthread_mutex_unlock( &perfMtx );
}

static void Chan_Append( perfChan_t *c, const char *s, int n )
{
	if ( !c->fp || n <= 0 ) {
		return;
	}
	if ( c->len[c->fill] + n > CHAN_CAP ) {
		Chan_Handoff( c );
		if ( c->len[c->fill] + n > CHAN_CAP ) {
			c->dropped++;	/* writer is stuck; never block the frame */
			return;
		}
	}
	memcpy( c->buf[c->fill] + c->len[c->fill], s, n );
	c->len[c->fill] += n;
}

static void Chan_Printf( perfChan_t *c, const char *fmt, ... ) __attribute__ ( ( format( printf, 2, 3 ) ) );
static void Chan_Printf( perfChan_t *c, const char *fmt, ... )
{
	char line[4096];
	va_list ap;
	int n;

	va_start( ap, fmt );
	n = vsnprintf( line, sizeof( line ), fmt, ap );
	va_end( ap );
	if ( n > (int)sizeof( line ) - 1 ) {
		n = sizeof( line ) - 1;
	}
	Chan_Append( c, line, n );
}

static qboolean Chan_Open( perfChan_t *c, const char *name )
{
	char osPath[MAX_OSPATH];
	char dirPath[MAX_OSPATH];
	const char *game = Cvar_VariableString( "fs_game" );

	Q_strncpyz( osPath, FS_BuildOSPath( Cvar_VariableString( "fs_homepath" ),
		game[0] ? game : BASEGAME, name ), sizeof( osPath ) );
	Q_strncpyz( dirPath, osPath, sizeof( dirPath ) );
	FS_CreatePath( dirPath );
	c->fp = fopen( osPath, "w" );
	if ( !c->fp ) {
		Com_Printf( "PERF: cannot open %s\n", osPath );
		return qfalse;
	}
	c->buf[0] = (char *)malloc( CHAN_CAP );
	c->buf[1] = (char *)malloc( CHAN_CAP );
	c->len[0] = c->len[1] = 0;
	c->fill = 0;
	c->queued = -1;
	Com_Printf( "PERF: logging to %s\n", osPath );
	return qtrue;
}

/* ------------------------------------------------------------------------- */
/* sysfs sampling                                                            */
/* ------------------------------------------------------------------------- */

#define MAX_ZONES 16
#define MAX_GPUF 4

static int zoneIdx[MAX_ZONES];
static char zoneType[MAX_ZONES][32];
static int numZones;
static const char *gpuPath[MAX_GPUF];
static int numGpu;

static const char *gpuCandidates[] = {
	"/sys/kernel/tegra_gpu/gpu_rate",
	"/sys/devices/57000000.gpu/devfreq/57000000.gpu/cur_freq",
	"/sys/class/devfreq/57000000.gpu/cur_freq",
	"/sys/devices/gpu.0/devfreq/gpu.0/cur_freq",
	"/sys/devices/platform/host1x/gk20a.0/devfreq/gk20a.0/cur_freq",
	"/sys/devices/platform/host1x/gpu.0/devfreq/gpu.0/cur_freq",
	NULL
};

static int ReadSysStr( const char *path, char *out, int size )
{
	int fd, n;

	out[0] = 0;
	fd = open( path, O_RDONLY );
	if ( fd < 0 ) {
		return 0;
	}
	n = read( fd, out, size - 1 );
	close( fd );
	if ( n <= 0 ) {
		out[0] = 0;
		return 0;
	}
	out[n] = 0;
	while ( n > 0 && ( out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ' ) ) {
		out[--n] = 0;
	}
	return 1;
}

static long long ReadSysInt( const char *path )
{
	char s[64];

	if ( !ReadSysStr( path, s, sizeof( s ) ) ) {
		return -1;
	}
	return atoll( s );
}

static void Perf_DiscoverSys( void )
{
	char path[128], type[64];
	int i;

	for ( i = 0; i < 40 && numZones < MAX_ZONES; i++ ) {
		Com_sprintf( path, sizeof( path ), "/sys/class/thermal/thermal_zone%d/temp", i );
		if ( ReadSysInt( path ) < 0 ) {
			continue;
		}
		Com_sprintf( path, sizeof( path ), "/sys/class/thermal/thermal_zone%d/type", i );
		if ( !ReadSysStr( path, type, sizeof( type ) ) ) {
			Q_strncpyz( type, "zone", sizeof( type ) );
		}
		zoneIdx[numZones] = i;
		Q_strncpyz( zoneType[numZones], type, sizeof( zoneType[0] ) );
		numZones++;
	}
	for ( i = 0; gpuCandidates[i] && numGpu < MAX_GPUF; i++ ) {
		if ( ReadSysInt( gpuCandidates[i] ) >= 0 ) {
			gpuPath[numGpu++] = gpuCandidates[i];
		}
	}
}

/* ------------------------------------------------------------------------- */
/* state                                                                     */
/* ------------------------------------------------------------------------- */

static long long phaseStart[PERF_NUM];
static int phaseAcc[PERF_NUM];
static int counterAcc[PERFC_NUM];

static long long sessionStart, lastEnd, lastSys, ivStart;
static int frameNo;
static qboolean filesOpened, opened_tried;

/* interval accumulators (reset after each summary) */
#define IV_MAX 4096
static int ivWall[IV_MAX];
static int ivN;
static long long ivSum[PERF_NUM], ivSimTicks;
static long long ivRs[40];	/* front back swap gpu gpuN draws verts idx upload scan submit surfs shaders */
static int ivMiss17, ivMiss25, ivMiss34;
static int ivCpu0Khz, ivCpuMaxKhz, ivTempMax;
static char ivMap[64];
static float ivOrg[3];

void Perf_Begin( int phase )
{
	if ( perf_level > 0 ) {
		phaseStart[phase] = Perf_Micros();
	}
}

void Perf_End( int phase )
{
	if ( perf_level > 0 && phaseStart[phase] ) {
		phaseAcc[phase] += (int)( Perf_Micros() - phaseStart[phase] );
		phaseStart[phase] = 0;
	}
}

void Perf_Count( int counter, int n )
{
	if ( perf_level > 0 ) {
		counterAcc[counter] += n;
	}
}

static void Perf_Mark_f( void )
{
	Chan_Printf( &chSys, "# MARK t_ms=%lld %s\n", ( Perf_Micros() - sessionStart ) / 1000, Cmd_Args() );
	Com_Printf( "PERF: mark recorded\n" );
}

static void Perf_OpenFiles( void )
{
	static const char *cvarList[] = {
		"com_maxfps", "r_swapInterval", "r_mode", "r_customwidth", "r_customheight", "r_picmip",
		"r_ext_max_anisotropy", "r_dynamiclight", "cg_shadows", "r_flares", "r_fastsky",
		"r_vertexLight", "com_busyWait", "r_perfDetail", "r_renderScale", "r_esStream", NULL
	};
	char stamp[32], name[96], tmp[128];
	time_t t = time( NULL );
	struct tm *tmv = localtime( &t );
	int i;

	opened_tried = qtrue;
	strftime( stamp, sizeof( stamp ), "%Y%m%d_%H%M%S", tmv );

	Com_sprintf( name, sizeof( name ), "perflog/frames_%s.csv", stamp );
	if ( !Chan_Open( &chFrames, name ) ) {
		return;
	}
	Com_sprintf( name, sizeof( name ), "perflog/sys_%s.csv", stamp );
	Chan_Open( &chSys, name );

	Perf_DiscoverSys();

	/* header comments (written through the normal path; flushed by the first interval) */
	for ( i = 0; i < 2; i++ ) {
		perfChan_t *c = i ? &chSys : &chFrames;

		Chan_Printf( c, "# VoyagerSP perf log, build %s %s\n", __DATE__, __TIME__ );
		Chan_Printf( c, "# started %s local; times are microseconds from CLOCK_MONOTONIC\n", stamp );
		if ( ReadSysStr( "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", tmp, sizeof( tmp ) ) ) {
			Chan_Printf( c, "# governor=%s\n", tmp );
		}
		Chan_Printf( c, "# cpu0 cpuinfo_max_khz=%lld\n",
			ReadSysInt( "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq" ) );
	}
	for ( i = 0; cvarList[i]; i++ ) {
		Chan_Printf( &chFrames, "# cvar %s=%s\n", cvarList[i], Cvar_VariableString( cvarList[i] ) );
	}
	Chan_Printf( &chFrames,
		"# Section times are INCLUSIVE: client_us includes screen_us includes cgdraw_us and the render passes; "
		"server_us is the HM server (little work in SP); sim_us/snap_us run inside screen_us.\n"
		"# gpu_us is the mean of timer queries that completed this frame (they lag 1-3 frames); gpu_n is how many.\n"
		"# swap_us is eglSwapBuffers (blocks on vsync / buffer queue). back_us includes swap_us.\n"
		"t_ms,frame,wall_us,wait_us,events_us,server_us,client_us,screen_us,sound_us,simticks,sim_us,snap_us,cgdraw_us,"
		"rframes,front_us,back_us,swap_us,gpu_us,gpu_n,draws,verts,idx,upload_b,scanidx,submit_us,surfs,shaders,"
		"surf_us,twod_us,flare_us,tess_us,clear_us,fence_us,scale_us,"
		"it_gen_us,it_lm_us,it_vl_us,deform_us,color_us,tc_us,state_us,mt_us,dlight_us,fog_us,stages,"
		"rgb_bad,rgb_idlight,rgb_ident,rgb_ent,rgb_1ment,rgb_exactvtx,rgb_vtx,rgb_1mvtx,rgb_wave,rgb_diffuse,rgb_fog,rgb_const,"
		"a_ident,a_skip,a_ent,a_1ment,a_vtx,a_1mvtx,a_spec,a_wave,a_portal,a_const,fogadj_us\n" );

	Chan_Printf( &chSys, "t_ms,map,x,y,z,cpu0_khz,cpu1_khz,cpu2_khz,cpu3_khz,cpu0_max_khz,cluster,sample_us" );
	for ( i = 0; i < numGpu; i++ ) {
		Chan_Printf( &chSys, ",gpu%d_rate", i );
	}
	for ( i = 0; i < numZones; i++ ) {
		Chan_Printf( &chSys, ",temp_%s_%d", zoneType[i], zoneIdx[i] );
	}
	Chan_Printf( &chSys, "\n" );

	perfQuit = 0;
	if ( pthread_create( &perfThread, NULL, Perf_WriterMain, NULL ) == 0 ) {
		perfThreadOn = 1;
	} else {
		Com_Printf( "PERF: writer thread failed; CSV disabled\n" );
		fclose( chFrames.fp ); chFrames.fp = NULL;
		if ( chSys.fp ) { fclose( chSys.fp ); chSys.fp = NULL; }
	}
	filesOpened = qtrue;
}

static void Perf_SampleSys( long long now )
{
	char path[128], cluster[16];
	int cpuKhz[4], i, maxKhz, tmax = -1;
	long long t0 = Perf_Micros();
	float org[3] = { 0, 0, 0 };
	char map[64];

	map[0] = 0;
	SP_PerfInfo( org, map, sizeof( map ) );

	for ( i = 0; i < 4; i++ ) {
		Com_sprintf( path, sizeof( path ), "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i );
		cpuKhz[i] = (int)ReadSysInt( path );
	}
	maxKhz = (int)ReadSysInt( "/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq" );
	if ( !ReadSysStr( "/sys/kernel/cluster/active", cluster, sizeof( cluster ) ) ) {
		Q_strncpyz( cluster, "?", sizeof( cluster ) );
	}

	if ( chSys.fp ) {
		Chan_Printf( &chSys, "%lld,%s,%.0f,%.0f,%.0f,%d,%d,%d,%d,%d,%s,", ( now - sessionStart ) / 1000, map,
			org[0], org[1], org[2], cpuKhz[0], cpuKhz[1], cpuKhz[2], cpuKhz[3], maxKhz, cluster );
		/* sample_us is only known after the reads below, so it is written last in the row's prefix */
		{
			long long gpuv[MAX_GPUF];
			int tv[MAX_ZONES];

			for ( i = 0; i < numGpu; i++ ) {
				gpuv[i] = ReadSysInt( gpuPath[i] );
			}
			for ( i = 0; i < numZones; i++ ) {
				Com_sprintf( path, sizeof( path ), "/sys/class/thermal/thermal_zone%d/temp", zoneIdx[i] );
				tv[i] = (int)ReadSysInt( path );
				if ( tv[i] > tmax ) {
					tmax = tv[i];
				}
			}
			Chan_Printf( &chSys, "%lld", Perf_Micros() - t0 );
			for ( i = 0; i < numGpu; i++ ) {
				Chan_Printf( &chSys, ",%lld", gpuv[i] );
			}
			for ( i = 0; i < numZones; i++ ) {
				Chan_Printf( &chSys, ",%d", tv[i] );
			}
			Chan_Printf( &chSys, "\n" );
		}
	}
	ivCpu0Khz = cpuKhz[0];
	ivCpuMaxKhz = maxKhz;
	ivTempMax = tmax;
	Q_strncpyz( ivMap, map, sizeof( ivMap ) );
	VectorCopy( org, ivOrg );
}

static int CmpInt( const void *a, const void *b )
{
	return *(const int *)a - *(const int *)b;
}

static void Perf_Summary( long long now )
{
	int n = ivN, i;
	double secs = ( now - ivStart ) / 1e6;
	long long sum = 0;
	int p50, p95, p99, mx;

	if ( n <= 0 ) {
		return;
	}
	for ( i = 0; i < n; i++ ) {
		sum += ivWall[i];
	}
	qsort( ivWall, n, sizeof( int ), CmpInt );
	p50 = ivWall[( n - 1 ) * 50 / 100];
	p95 = ivWall[( n - 1 ) * 95 / 100];
	p99 = ivWall[( n - 1 ) * 99 / 100];
	mx = ivWall[n - 1];

	Com_Printf( "PERF %s %.0fs n=%d fps=%.1f wall_ms avg=%.1f p50=%.1f p95=%.1f p99=%.1f max=%.1f | "
		">17ms=%.1f%% >25ms=%.1f%% >34ms=%.1f%%\n",
		ivMap, secs, n, n / secs, sum / 1000.0 / n, p50 / 1000.0, p95 / 1000.0, p99 / 1000.0, mx / 1000.0,
		100.0 * ivMiss17 / n, 100.0 * ivMiss25 / n, 100.0 * ivMiss34 / n );
	Com_Printf( "PERF   avg_ms wait=%.1f ev=%.1f cl=%.1f scr=%.1f snd=%.1f | sim ticks/f=%.2f tick=%.1f snap=%.1f cgdraw=%.1f | "
		"front=%.1f back=%.1f swap=%.1f gpu=%.1f\n",
		ivSum[PERF_WAIT] / 1000.0 / n, ivSum[PERF_EVENTS] / 1000.0 / n, ivSum[PERF_CLIENT] / 1000.0 / n,
		ivSum[PERF_SCREEN] / 1000.0 / n, ivSum[PERF_SOUND] / 1000.0 / n,
		(double)ivSimTicks / n, ivSum[PERF_SIMTICK] / 1000.0 / n, ivSum[PERF_SNAPSHOT] / 1000.0 / n,
		ivSum[PERF_CGDRAW] / 1000.0 / n,
		ivRs[0] / 1000.0 / n, ivRs[1] / 1000.0 / n, ivRs[2] / 1000.0 / n,
		ivRs[4] ? ivRs[3] / 1000.0 / ivRs[4] : -1.0 );
	Com_Printf( "PERF   per frame: draws=%.0f verts=%.0f idx=%.0f upload=%.0fKB surfs=%.0f shaders=%.0f | "
		"cpu0=%dMHz max=%dMHz tempmax=%d pos=(%.0f %.0f %.0f)\n",
		(double)ivRs[5] / n, (double)ivRs[6] / n, (double)ivRs[7] / n, ivRs[8] / 1024.0 / n,
		(double)ivRs[11] / n, (double)ivRs[12] / n,
		ivCpu0Khz / 1000, ivCpuMaxKhz / 1000, ivTempMax, ivOrg[0], ivOrg[1], ivOrg[2] );

	Com_Printf( "PERF   back avg_ms: surf3d=%.1f 2d=%.1f flare=%.1f clear=%.1f tess=%.1f submit=%.1f fence=%.1f scale=%.1f\n",
		ivRs[13] / 1000.0 / n, ivRs[14] / 1000.0 / n, ivRs[15] / 1000.0 / n, ivRs[17] / 1000.0 / n,
		ivRs[16] / 1000.0 / n, ivRs[10] / 1000.0 / n, ivRs[18] / 1000.0 / n, ivRs[19] / 1000.0 / n );

	if ( ivRs[16] ) {
		Com_Printf( "PERF   tess avg_ms: generic=%.1f lightmapped=%.1f vertlit=%.1f | deform=%.1f color=%.1f tc=%.1f state=%.1f multitex=%.1f dlight=%.1f fog=%.1f | stages/frame=%.0f\n",
			ivRs[20] / 1000.0 / n, ivRs[21] / 1000.0 / n, ivRs[22] / 1000.0 / n, ivRs[23] / 1000.0 / n,
			ivRs[24] / 1000.0 / n, ivRs[25] / 1000.0 / n, ivRs[26] / 1000.0 / n, ivRs[27] / 1000.0 / n,
			ivRs[28] / 1000.0 / n, ivRs[29] / 1000.0 / n, (double)ivRs[30] / n );
	}

	ivN = 0;
	ivMiss17 = ivMiss25 = ivMiss34 = 0;
	ivSimTicks = 0;
	memset( ivSum, 0, sizeof( ivSum ) );
	memset( ivRs, 0, sizeof( ivRs ) );
	ivStart = now;
}

void Perf_FrameEnd( void )
{
	long long now;
	perfRenderStats_t rs;
	int wall, i, interval;
	int simTicks;
	char line[1024];

	perf_level = com_perflog ? com_perflog->integer : 0;
	if ( perf_level <= 0 ) {
		memset( phaseAcc, 0, sizeof( phaseAcc ) );
		memset( counterAcc, 0, sizeof( counterAcc ) );
		return;
	}
	if ( perf_level >= 2 && !opened_tried ) {
		Perf_OpenFiles();
	}

	now = Perf_Micros();
	if ( !lastEnd ) {
		lastEnd = lastSys = ivStart = now;
		memset( phaseAcc, 0, sizeof( phaseAcc ) );
		memset( counterAcc, 0, sizeof( counterAcc ) );
		return;
	}
	wall = (int)( now - lastEnd );
	lastEnd = now;

	memset( &rs, 0, sizeof( rs ) );
#ifndef DEDICATED
	CL_GetRenderPerfStats( &rs );
#endif
	simTicks = counterAcc[PERFC_SIMTICKS];

	if ( now - lastSys >= 1000000 ) {
		lastSys = now;
		Perf_SampleSys( now );
	}

	if ( perf_level >= 2 && chFrames.fp ) {
		int n = snprintf( line, sizeof( line ),
			"%lld,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
			( now - sessionStart ) / 1000, frameNo, wall,
			phaseAcc[PERF_WAIT], phaseAcc[PERF_EVENTS], phaseAcc[PERF_SERVER], phaseAcc[PERF_CLIENT],
			phaseAcc[PERF_SCREEN], phaseAcc[PERF_SOUND], simTicks, phaseAcc[PERF_SIMTICK],
			phaseAcc[PERF_SNAPSHOT], phaseAcc[PERF_CGDRAW],
			rs.frames, rs.frontUs, rs.backUs, rs.swapUs,
			rs.gpuCount ? rs.gpuUs / rs.gpuCount : -1, rs.gpuCount,
			rs.draws, rs.verts, rs.indices, rs.uploadBytes, rs.scanIdx, rs.submitUs, rs.surfs, rs.shaders,
			rs.surfUs, rs.twoDUs, rs.flareUs, rs.tessUs, rs.clearUs, rs.fenceUs, rs.scaleUs,
			rs.itGenUs, rs.itLmUs, rs.itVlUs, rs.deformUs, rs.colorUs, rs.tcUs, rs.stateUs, rs.mtUs, rs.dlightUs, rs.fogUs, rs.stages );
		{
			int k;

			for ( k = 0; k < 12 && n < (int)sizeof( line ) - 16; k++ ) {
				n += snprintf( line + n - 1, sizeof( line ) - n + 1, ",%d\n", rs.rgbUs[k] ) - 1;
			}
			for ( k = 0; k < 10 && n < (int)sizeof( line ) - 16; k++ ) {
				n += snprintf( line + n - 1, sizeof( line ) - n + 1, ",%d\n", rs.alphaUs[k] ) - 1;
			}
			n += snprintf( line + n - 1, sizeof( line ) - n + 1, ",%d\n", rs.fogAdjUs ) - 1;
		}
		if ( n > (int)sizeof( line ) - 1 ) {
			n = sizeof( line ) - 1;
		}
		Chan_Append( &chFrames, line, n );
		if ( chFrames.len[chFrames.fill] > CHAN_CAP / 2 ) {
			Chan_Handoff( &chFrames );
		}
	}

	/* interval statistics */
	if ( ivN < IV_MAX ) {
		ivWall[ivN++] = wall;
	}
	if ( wall > 17000 ) ivMiss17++;
	if ( wall > 25000 ) ivMiss25++;
	if ( wall > 34000 ) ivMiss34++;
	for ( i = 0; i < PERF_NUM; i++ ) {
		ivSum[i] += phaseAcc[i];
	}
	ivSimTicks += simTicks;
	ivRs[0] += rs.frontUs;  ivRs[1] += rs.backUs;   ivRs[2] += rs.swapUs;
	ivRs[3] += rs.gpuUs;    ivRs[4] += rs.gpuCount; ivRs[5] += rs.draws;
	ivRs[6] += rs.verts;    ivRs[7] += rs.indices;  ivRs[8] += rs.uploadBytes;
	ivRs[9] += rs.scanIdx;  ivRs[10] += rs.submitUs; ivRs[11] += rs.surfs;
	ivRs[12] += rs.shaders;
	ivRs[13] += rs.surfUs;  ivRs[14] += rs.twoDUs;  ivRs[15] += rs.flareUs;
	ivRs[16] += rs.tessUs;  ivRs[17] += rs.clearUs; ivRs[18] += rs.fenceUs;
	ivRs[19] += rs.scaleUs;
	ivRs[20] += rs.itGenUs; ivRs[21] += rs.itLmUs; ivRs[22] += rs.itVlUs;
	ivRs[23] += rs.deformUs; ivRs[24] += rs.colorUs; ivRs[25] += rs.tcUs;
	ivRs[26] += rs.stateUs; ivRs[27] += rs.mtUs; ivRs[28] += rs.dlightUs;
	ivRs[29] += rs.fogUs; ivRs[30] += rs.stages;

	interval = com_perflogInterval ? com_perflogInterval->integer : 5;
	if ( interval < 1 ) {
		interval = 1;
	}
	if ( now - ivStart >= (long long)interval * 1000000 ) {
		Perf_Summary( now );
		Chan_Handoff( &chFrames );
		Chan_Handoff( &chSys );
	}

	memset( phaseAcc, 0, sizeof( phaseAcc ) );
	memset( counterAcc, 0, sizeof( counterAcc ) );
	frameNo++;
}

void Perf_Init( void )
{
	com_perflog = Cvar_Get( "com_perflog", "2", CVAR_ARCHIVE );
	com_perflogInterval = Cvar_Get( "com_perflogInterval", "5", CVAR_ARCHIVE );
	Cmd_AddCommand( "perfmark", Perf_Mark_f );
	sessionStart = Perf_Micros();
	perf_level = com_perflog->integer;
}

void Perf_Shutdown( void )
{
	if ( perfThreadOn ) {
		Chan_Handoff( &chFrames );
		Chan_Handoff( &chSys );
		pthread_mutex_lock( &perfMtx );
		perfQuit = 1;
		pthread_cond_signal( &perfCv );
		pthread_mutex_unlock( &perfMtx );
		pthread_join( perfThread, NULL );
		perfThreadOn = 0;
		/* the writer is gone: write whatever the last handoff could not queue */
		if ( chFrames.fp && chFrames.len[chFrames.fill] > 0 ) {
			fwrite( chFrames.buf[chFrames.fill], 1, chFrames.len[chFrames.fill], chFrames.fp );
		}
		if ( chSys.fp && chSys.len[chSys.fill] > 0 ) {
			fwrite( chSys.buf[chSys.fill], 1, chSys.len[chSys.fill], chSys.fp );
		}
	}
	if ( chFrames.fp ) {
		if ( chFrames.dropped ) {
			Com_Printf( "PERF: %d frame rows dropped (writer stalled)\n", chFrames.dropped );
		}
		fclose( chFrames.fp );
		chFrames.fp = NULL;
	}
	if ( chSys.fp ) {
		fclose( chSys.fp );
		chSys.fp = NULL;
	}
	perf_level = 0;
}
