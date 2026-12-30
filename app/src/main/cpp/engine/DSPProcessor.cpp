#include "engine/DSPProcessor.h"

// DSPProcessor is intentionally header-only today: the v0.1 stage is a gain and
// meter pass with no state beyond atomics. This translation unit keeps the file
// layout promised by the project structure and gives future processing modules a
// place to land without changing the build.
