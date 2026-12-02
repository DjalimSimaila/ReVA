// Unique unité de compilation contenant l'implémentation de miniaudio (header-only).
#if __has_include(<miniaudio/miniaudio.h>)
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio/miniaudio.h>
#elif __has_include(<miniaudio.h>)
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#endif
