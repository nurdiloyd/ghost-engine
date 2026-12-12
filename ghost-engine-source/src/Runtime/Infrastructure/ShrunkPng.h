#pragma once

#include "Infrastructure/GhostApi.h"

#include <vector>

// A picture for a model to look at (architect-agent.md M4, input-layers.md M2):
// RGB rows as OpenGL reads them, the bottom row first, shrunk by a whole factor
// to at most `maxWidth` across and written as a PNG the right way up. Each
// pixel kept is the average of the box it stands for, which keeps thin lines and
// small text legible where keeping every nth pixel would not. False when there
// is nothing to write.
GHOST_API bool EncodeShrunkPng(const std::vector<unsigned char>& bottomUpRgb, int width, int height, int maxWidth,
                               std::vector<unsigned char>& outPng, int& outWidth, int& outHeight);

// The same picture as a JPEG of `quality` (1 to 100), for a stream of them
// (/frame, modelling-pipeline.md M3): a tenth of a PNG's bytes and time.
GHOST_API bool EncodeShrunkJpeg(const std::vector<unsigned char>& bottomUpRgb, int width, int height, int maxWidth,
                                int quality, std::vector<unsigned char>& outJpeg, int& outWidth, int& outHeight);
