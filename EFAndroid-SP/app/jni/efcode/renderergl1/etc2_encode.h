#ifndef ETC2_ENCODE_H
#define ETC2_ENCODE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t ETC2_EncodedSize( int width, int height, int alpha );
int ETC2_Encode( const unsigned char *rgba, int width, int height, int alpha,
	unsigned char *output, size_t outputSize );

#ifdef __cplusplus
}
#endif
#endif
