#pragma once
#include "Infrastructure/MeshImport.h"

// Splits a read mesh's triangles until none of their edges is longer than
// `longest` metres along the ground (x and z), for a world that is bent as it
// is drawn (Contexts/Game/WorldBend.h): the bend moves corners, and a slab
// whose corners are ten metres apart would run straight between them, under
// the sand it lies on. Three vertices a triangle before and after, each
// section the run of its own. An edge two triangles share is split at the same
// places in both, so no crack opens along it. What it looks like flat is as it
// was, to the bit where nothing is split.
void SplitLongEdges(MeshImport& import, float longest);
