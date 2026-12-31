#pragma once

#include "Contexts/Game/GroundLayer.h"

#include <cstdint>

// A ground layer's marks and how deep each is pressed, side by side, as the
// renderer's RG8_SNORM array of them takes a rectangle (sands-engine.md E19e,
// E91): the rectangle of each chunk-sized grid, row after row, none of either
// where its grid is null; a mark's 0 to 255 halved to 0 to 127, and a pressed
// byte as it is, a signed one. Optimised in every build (the engine's CMakeLists): a whole
// chunk is 640,000 of them, which at -O0 took 13 ms of a Debug editor's frame.
void PairGroundLayerMarks(const std::uint8_t* marks, const std::uint8_t* pressed, int side,
                          const GroundLayerRectangle& rectangle, std::uint8_t* outPairs);

// The same with how deep each mark was dug beside those (GroundLayer's
// HasMarkDepths), as the renderer's RGBA8_SNORM array takes it: four bytes a
// mark, the mark, its pressed byte, 0, and its depth halved as a mark is.
void WeaveGroundLayerMarks(const std::uint8_t* marks, const std::uint8_t* pressed, const std::uint8_t* depths, int side,
                           const GroundLayerRectangle& rectangle, std::uint8_t* outFours);
