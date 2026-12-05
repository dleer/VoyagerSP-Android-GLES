#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "../es_compat.c"
#undef main

refimport_t ri;
void *SDLCALL SDL_GL_GetProcAddress( const char *name ) { (void)name; return NULL; }

static int enables, disables, constants, uploads, pointers;
static int compressedUploads, plainUploads, failAlpha;
static GLsizeiptr allocatedBytes;
static int draws;
static GLuint boundTexture = 42;
static GLenum pendingError;

static void APIENTRY test_enable( GLuint index ) { (void)index; enables++; }
static void APIENTRY test_disable( GLuint index ) { (void)index; disables++; }
static void APIENTRY test_constant( GLuint index, const GLfloat *value )
{
	(void)index;
	assert( value );
	constants++;
}
static void APIENTRY test_upload( GLenum target, GLintptr offset, GLsizeiptr size, const void *data )
{
	(void)target; (void)offset;
	assert( size > 0 && data );
	uploads++;
}
static void APIENTRY test_pointer( GLuint index, GLint size, GLenum type, GLboolean normalized,
	GLsizei stride, const void *pointer )
{
	(void)index; (void)size; (void)type; (void)normalized; (void)stride; (void)pointer;
	pointers++;
}
static void APIENTRY test_gen_textures( GLsizei n, GLuint *ids )
{
	assert( n == 1 );
	*ids = 7;
}
static void APIENTRY test_delete_textures( GLsizei n, const GLuint *ids )
{
	assert( n == 1 && *ids == 7 );
}
static void APIENTRY test_bind_texture( GLenum target, GLuint id )
{
	assert( target == GL_TEXTURE_2D );
	boundTexture = id;
}
static void APIENTRY test_get_integer( GLenum name, GLint *value )
{
	assert( name == GL_TEXTURE_BINDING_2D );
	*value = (GLint)boundTexture;
}
static GLenum APIENTRY test_get_error( void )
{
	GLenum error = pendingError;
	pendingError = GL_NO_ERROR;
	return error;
}
static void APIENTRY test_compressed_texture( GLenum target, GLint level, GLenum format,
	GLsizei width, GLsizei height, GLint border, GLsizei size, const void *data )
{
	(void)level; (void)width; (void)height;
	assert( target == GL_TEXTURE_2D && border == 0 && data );
	assert( ( format == GL_COMPRESSED_RGB8_ETC2 && size == 8 ) ||
		( format == GL_COMPRESSED_RGBA8_ETC2_EAC && size == 16 ) );
	compressedUploads++;
	if ( failAlpha && format == GL_COMPRESSED_RGBA8_ETC2_EAC ) pendingError = GL_INVALID_ENUM;
}
static void APIENTRY test_plain_texture( GLenum target, GLint level, GLint internalFormat,
	GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void *data )
{
	(void)target; (void)level; (void)width; (void)height; (void)border; (void)format; (void)type; (void)data;
	assert( internalFormat == GL_RGBA8 );
	plainUploads++;
}
static void APIENTRY test_bind_vertex_array( GLuint id ) { (void)id; }
static void APIENTRY test_bind_buffer( GLenum target, GLuint id ) { (void)target; (void)id; }
static void APIENTRY test_buffer_data( GLenum target, GLsizeiptr size, const void *data, GLenum usage )
{
	(void)target; (void)data; (void)usage;
	allocatedBytes = size;
}
static void APIENTRY test_uniform_1i( GLint location, GLint value ) { (void)location; (void)value; }
static void APIENTRY test_draw_arrays( GLenum mode, GLint first, GLsizei count )
{
	(void)mode; (void)first; (void)count;
	draws++;
}
static void *test_alloc( int size ) { return malloc( size ); }
static void test_free( void *p ) { free( p ); }

int main( void )
{
	float vertices[6] = { 0 };
	byte image[4 * 4 * 4] = { 0 };
	escArray_t array = { vertices, 3, GL_FLOAT, 0, qtrue };

	esEnableVertexAttribArray = test_enable;
	esDisableVertexAttribArray = test_disable;
	esVertexAttrib4fv = test_constant;
	esBufferSubData = test_upload;
	esVertexAttribPointer = test_pointer;
	memset( &esc, 0, sizeof( esc ) );

	assert( ESC_StreamArray( ESC_ATTR_POS, &array, 2, 0, NULL ) == sizeof( vertices ) );
	ESC_StreamArray( ESC_ATTR_POS, &array, 2, 0, NULL );
	assert( enables == 1 && uploads == 2 && pointers == 2 );

	array.enabled = qfalse;
	ESC_StreamArray( ESC_ATTR_POS, &array, 2, 0, NULL );
	ESC_StreamArray( ESC_ATTR_POS, &array, 2, 0, NULL );
	assert( disables == 1 && constants == 2 );

	array.enabled = qtrue;
	ESC_StreamArray( ESC_ATTR_POS, &array, 2, 0, NULL );
	assert( enables == 2 && uploads == 3 && pointers == 3 );

	{
		float coordinates[4] = { 0 };
		escArray_t color = { 0 };
		escArray_t tc[2] = {
			{ coordinates, 2, GL_FLOAT, 0, qtrue },
			{ coordinates, 2, GL_FLOAT, 0, qtrue }
		};
		memset( &esc, 0, sizeof( esc ) );
		esc.ready = qtrue;
		esc.uniValid = qtrue;
		esc.tex2d[0] = qtrue;
		esc.lastTm0 = 1;
		esBindVertexArray = test_bind_vertex_array;
		esBindBuffer = test_bind_buffer;
		esBufferData = test_buffer_data;
		esUniform1i = test_uniform_1i;
		esDrawArrays = test_draw_arrays;
		uploads = 0;
		ESC_Submit( GL_TRIANGLES, &array, &color, tc, 2, 2, 0, NULL );
		assert( uploads == 2 && allocatedBytes == 40 && draws == 1 );
		esc.tex2d[1] = qtrue;
		ESC_Submit( GL_TRIANGLES, &array, &color, tc, 2, 2, 0, NULL );
		assert( uploads == 5 && allocatedBytes == 56 && draws == 2 );
	}

	esGenTextures = test_gen_textures;
	esDeleteTextures = test_delete_textures;
	esBindTexture = test_bind_texture;
	esGetIntegerv = test_get_integer;
	esGetError = test_get_error;
	esCompressedTexImage2D = test_compressed_texture;
	esTexImage2D = test_plain_texture;
	ri.Hunk_AllocateTempMemory = test_alloc;
	ri.Hunk_FreeTempMemory = test_free;

	assert( ESC_HasETC2() && boundTexture == 42 );
	failAlpha = 1;
	assert( !ESC_HasETC2() && boundTexture == 42 );
	failAlpha = 0;
	esc_TexImage2D( GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB8_ETC2, 4, 4, 0,
		GL_RGBA, GL_UNSIGNED_BYTE, image );
	esc_TexImage2D( GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, image );
	assert( compressedUploads == 5 && plainUploads == 1 );
	return 0;
}
