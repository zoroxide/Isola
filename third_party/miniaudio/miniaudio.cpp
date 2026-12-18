// The one translation unit that compiles miniaudio (https://miniaud.io, public domain / MIT-0),
// with Ogg Vorbis decoding through stb_vorbis. WAV, FLAC and MP3 are decoded by miniaudio itself.
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MA_NO_ENCODING
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

// The stb_vorbis implementation has to come after miniaudio's
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
