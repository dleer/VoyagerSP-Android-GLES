/*
SDL window + OpenGL ES 3.2 context for the renderergl1 module (GLimp_* entry
points), plus the glconfig_t setup renderergl1 expects from its platform layer.

Fixed-function GL is provided by ESC_Init() (es_compat.c).
*/
#include "es_compat.h"

#include <SDL.h>
#include <string.h>


static SDL_Window	*es_window = NULL;
static SDL_GLContext es_context = NULL;
static qboolean		es_videoInited = qfalse;

static void GLimp_ModeFromCvars( int *width, int *height, qboolean *fullscreen )
{
	int mode = ri.Cvar_VariableIntegerValue( "r_mode" );
	float aspect;

	*fullscreen = ri.Cvar_VariableIntegerValue( "r_fullscreen" ) ? qtrue : qfalse;
	if ( mode < -1 ) {
		SDL_DisplayMode dm;
		if ( SDL_GetDesktopDisplayMode( 0, &dm ) == 0 ) {
			*width = dm.w;
			*height = dm.h;
			return;
		}
		mode = 3;
	}
	if ( !R_GetModeInfo( width, height, &aspect, mode ) ) {
		*width = 1280;
		*height = 720;
	}
}

static void GLimp_InitExtensions( void )
{
	glConfig.textureCompression = TC_NONE;
	glConfig.textureEnvAddAvailable = qfalse;
	glConfig.numTextureUnits = 1;
	textureFilterAnisotropic = qfalse;
	maxAnisotropy = 0;
	haveClampToEdge = qtrue;

	if ( !r_allowExtensions->integer ) {
		ri.Printf( PRINT_ALL, "* IGNORING OPENGL EXTENSIONS *\n" );
		qglActiveTextureARB = NULL;
		qglClientActiveTextureARB = NULL;
		qglMultiTexCoord2fARB = NULL;
		qglLockArraysEXT = NULL;
		qglUnlockArraysEXT = NULL;
		return;
	}

	ri.Printf( PRINT_ALL, "Initializing OpenGL extensions\n" );

	if ( r_ext_compressed_textures->integer ) {
		if ( ESC_HasETC2() ) {
			glConfig.textureCompression = TC_ETC2;
			ri.Printf( PRINT_ALL, "...using ETC2 texture compression\n" );
		} else {
			ri.Printf( PRINT_WARNING, "...ETC2 test upload failed; using uncompressed textures\n" );
		}
	}

	// Multitexture, texture env add and fixed 2-unit combine are provided by
	// the shader emulation, so they do not depend on driver extensions.
	if ( r_ext_multitexture->value ) {
		glConfig.numTextureUnits = 2;
		ri.Printf( PRINT_ALL, "...using emulated multitexture (2 units)\n" );
	} else {
		qglActiveTextureARB = NULL;
		qglClientActiveTextureARB = NULL;
		qglMultiTexCoord2fARB = NULL;
		ri.Printf( PRINT_ALL, "...ignoring multitexture\n" );
	}

	if ( r_ext_compiled_vertex_array->value ) {
		ri.Printf( PRINT_ALL, "...using emulated compiled vertex arrays\n" );
	} else {
		qglLockArraysEXT = NULL;
		qglUnlockArraysEXT = NULL;
	}

	if ( r_ext_texture_env_add->integer ) {
		glConfig.textureEnvAddAvailable = qtrue;
		ri.Printf( PRINT_ALL, "...using emulated GL_ADD texture env\n" );
	}

	if ( SDL_GL_ExtensionSupported( "GL_EXT_texture_filter_anisotropic" ) ) {
		if ( r_ext_texture_filter_anisotropic->integer ) {
			GLint max = 0;

			qglGetIntegerv( GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max );
			if ( max > 1 ) {
				textureFilterAnisotropic = qtrue;
				maxAnisotropy = max;
				ri.Printf( PRINT_ALL, "...using GL_EXT_texture_filter_anisotropic (max: %d)\n", max );
			}
		} else {
			ri.Printf( PRINT_ALL, "...ignoring GL_EXT_texture_filter_anisotropic\n" );
		}
	} else {
		ri.Printf( PRINT_ALL, "...GL_EXT_texture_filter_anisotropic not found\n" );
	}
}

void GLimp_Init( qboolean fixedFunction )
{
	SDL_DisplayMode dm;
	const char *str;
	int width = 0, height = 0, dw = 0, dh = 0;
	qboolean fullscreen = qfalse;
	Uint32 flags;

	(void)fixedFunction;

	ri.Sys_GLimpInit();

	if ( !SDL_WasInit( SDL_INIT_VIDEO ) ) {
		if ( SDL_Init( SDL_INIT_VIDEO ) != 0 ) {
			ri.Error( ERR_FATAL, "GLimp_Init: SDL_Init(VIDEO) failed: %s", SDL_GetError() );
		}
	}
	es_videoInited = qtrue;

	SDL_SetHint( SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight" );

	if ( SDL_GetDesktopDisplayMode( 0, &dm ) != 0 ) {
		dm.w = 1280;
		dm.h = 720;
		dm.refresh_rate = 60;
	}

#ifdef __ANDROID__
	width = dm.w;
	height = dm.h;
	fullscreen = qtrue;
#else
	GLimp_ModeFromCvars( &width, &height, &fullscreen );
#endif

	SDL_GL_ResetAttributes();
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES );
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 3 );
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 2 );
	SDL_GL_SetAttribute( SDL_GL_RED_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_GREEN_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_BLUE_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_ALPHA_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, 24 );
	SDL_GL_SetAttribute( SDL_GL_STENCIL_SIZE, 8 );
	SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );

	flags = SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN;
	if ( fullscreen ) {
		flags |= SDL_WINDOW_FULLSCREEN;
	}

	es_window = SDL_CreateWindow( CLIENT_WINDOW_TITLE, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		width, height, flags );
	if ( !es_window ) {
		ri.Error( ERR_FATAL, "GLimp_Init: SDL_CreateWindow failed: %s", SDL_GetError() );
	}

	es_context = SDL_GL_CreateContext( es_window );
	if ( !es_context || SDL_GL_MakeCurrent( es_window, es_context ) != 0 ) {
		ri.Error( ERR_FATAL, "GLimp_Init: OpenGL ES 3.2 context creation failed: %s", SDL_GetError() );
	}

	if ( !ESC_Init() ) {
		ri.Error( ERR_FATAL, "GLimp_Init: this device does not provide a usable OpenGL ES 3.x context" );
	}
	if ( !QGLES_VERSION_ATLEAST( 3, 2 ) ) {
		ri.Printf( PRINT_WARNING, "GLimp_Init: OpenGL ES 3.2 requested, driver reports %d.%d\n",
			qglesMajorVersion, qglesMinorVersion );
	}

	SDL_GL_SetSwapInterval( r_swapInterval->integer ? 1 : 0 );

	SDL_GL_GetDrawableSize( es_window, &dw, &dh );
	if ( dw <= 0 || dh <= 0 ) {
		SDL_GetWindowSize( es_window, &dw, &dh );
	}

	Com_Memset( &glConfig, 0, sizeof( glConfig ) );
	glConfig.vidWidth = dw;
	glConfig.vidHeight = dh;
	glConfig.windowAspect = dh ? (float)dw / (float)dh : 4.0f / 3.0f;
	displayAspect = glConfig.windowAspect;
	glConfig.displayFrequency = dm.refresh_rate;
	glConfig.isFullscreen = fullscreen;
	glConfig.stereoEnabled = qfalse;
	glConfig.deviceSupportsGamma = qfalse;	// renderergl1 then applies gamma in software
	glConfig.colorBits = 32;
	glConfig.depthBits = 24;
	glConfig.stencilBits = 8;
	glConfig.driverType = GLDRV_ICD;
	glConfig.hardwareType = GLHW_GENERIC;

	str = (const char *)qglGetString( GL_VENDOR );
	Q_strncpyz( glConfig.vendor_string, str ? str : "", sizeof( glConfig.vendor_string ) );
	str = (const char *)qglGetString( GL_RENDERER );
	Q_strncpyz( glConfig.renderer_string, str ? str : "", sizeof( glConfig.renderer_string ) );
	str = (const char *)qglGetString( GL_VERSION );
	Q_strncpyz( glConfig.version_string, str ? str : "", sizeof( glConfig.version_string ) );
	str = (const char *)qglGetString( GL_EXTENSIONS );
	Q_strncpyz( glConfig.extensions_string, str ? str : "", sizeof( glConfig.extensions_string ) );

	GLimp_InitExtensions();

	ri.Printf( PRINT_ALL, "GLES: %dx%d %s, \"%s\", %s\n", dw, dh, fullscreen ? "fullscreen" : "windowed",
		glConfig.renderer_string, glConfig.version_string );

	ri.IN_Init( es_window );
}

void GLimp_Shutdown( void )
{
	ri.IN_Shutdown();
	ESC_Shutdown();
	if ( es_context ) {
		SDL_GL_DeleteContext( es_context );
		es_context = NULL;
	}
	if ( es_window ) {
		SDL_DestroyWindow( es_window );
		es_window = NULL;
	}
	if ( es_videoInited ) {
		SDL_QuitSubSystem( SDL_INIT_VIDEO );
		es_videoInited = qfalse;
	}
}

void GLimp_EndFrame( void )
{
	if ( r_swapInterval->modified ) {
		r_swapInterval->modified = qfalse;
		SDL_GL_SetSwapInterval( r_swapInterval->integer ? 1 : 0 );
	}
	if ( es_window ) {
		SDL_GL_SwapWindow( es_window );
	}
}

void GLimp_Minimize( void )
{
	if ( es_window ) {
		SDL_MinimizeWindow( es_window );
	}
}

void GLimp_LogComment( char *comment )
{
	(void)comment;
}

void GLimp_SetGamma( unsigned char red[256], unsigned char green[256], unsigned char blue[256] )
{
	(void)red; (void)green; (void)blue;
}

#ifdef USE_FLEXIBLE_DISPLAY
qboolean GLimp_ResizeWindow( int width, int height )
{
	glConfig.vidWidth = width;
	glConfig.vidHeight = height;
	glConfig.windowAspect = (float)width / (float)height;
	displayAspect = glConfig.windowAspect;
	return qtrue;
}
#endif
