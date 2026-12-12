// miniaudio's single-header implementation, in a translation unit of its own so
// that its compile time and its warnings stay out of everybody else's.
//
// Not under src/Plugins/: nothing is vendored here. The header is fetched by
// CMake like every other dependency, and this file only asks for its bodies.
#define MINIAUDIO_IMPLEMENTATION
#include "Infrastructure/Audio/MiniaudioConfig.h"
