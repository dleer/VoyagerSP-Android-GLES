#include "etc2_encode.h"
#include "etcpak/ProcessRGB.hpp"

#include <cstdint>
#include <cstring>
#include <limits>

size_t ETC2_EncodedSize( int width, int height, int alpha )
{
	if ( width <= 0 || height <= 0 ) return 0;
	const size_t columns = ( static_cast<size_t>( width ) + 3 ) / 4;
	const size_t rows = ( static_cast<size_t>( height ) + 3 ) / 4;
	const size_t blockSize = alpha ? 16 : 8;
	if ( columns > std::numeric_limits<size_t>::max() / rows / blockSize ) return 0;
	return columns * rows * blockSize;
}

int ETC2_Encode( const unsigned char *rgba, int width, int height, int alpha,
	unsigned char *output, size_t outputSize )
{
	const size_t required = ETC2_EncodedSize( width, height, alpha );
	if ( !rgba || !output || !required || outputSize < required ) return 0;

	const size_t columns = ( static_cast<size_t>( width ) + 3 ) / 4;
	const size_t rows = ( static_cast<size_t>( height ) + 3 ) / 4;
	const size_t blockSize = alpha ? 16 : 8;
	for ( size_t by = 0; by < rows; ++by ) {
		for ( size_t bx = 0; bx < columns; ++bx ) {
			uint32_t pixels[16];
			uint64_t block[2];
			for ( size_t y = 0; y < 4; ++y ) {
				const size_t py = by * 4 + y < static_cast<size_t>( height ) ? by * 4 + y : height - 1;
				for ( size_t x = 0; x < 4; ++x ) {
					const size_t px = bx * 4 + x < static_cast<size_t>( width ) ? bx * 4 + x : width - 1;
					const unsigned char *p = rgba + ( py * static_cast<size_t>( width ) + px ) * 4;
					pixels[y * 4 + x] = static_cast<uint32_t>( p[2] ) |
						( static_cast<uint32_t>( p[1] ) << 8 ) |
						( static_cast<uint32_t>( p[0] ) << 16 ) |
						( static_cast<uint32_t>( p[3] ) << 24 );
				}
			}
			if ( alpha ) CompressEtc2Rgba( pixels, block, 1, 4, false );
			else CompressEtc2Rgb( pixels, block, 1, 4, false );
			std::memcpy( output + ( by * columns + bx ) * blockSize, block, blockSize );
		}
	}
	return 1;
}
