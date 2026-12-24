// Radia 시각화의 종류다(Docs/Design/Renderer 37.5j절 5). C++ RadiaVisualization과 값이 같다. 읽는 쪽은
// Radia/RadiaVisualizeScene.rsf다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RADIA_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RADIA_CONSTANT inline constexpr rocks::uint32
#endif

ROCKS_RADIA_CONSTANT RadiaVisualizeScene = 2u;
ROCKS_RADIA_CONSTANT RadiaVisualizeSurfaceCache = 3u;
ROCKS_RADIA_CONSTANT RadiaVisualizeGeometryNormals = 4u;
ROCKS_RADIA_CONSTANT RadiaVisualizeAlbedo = 5u;
ROCKS_RADIA_CONSTANT RadiaVisualizeNormals = 6u;
ROCKS_RADIA_CONSTANT RadiaVisualizeEmissive = 7u;
ROCKS_RADIA_CONSTANT RadiaVisualizeCardWeights = 8u;
ROCKS_RADIA_CONSTANT RadiaVisualizeDirectLighting = 9u;
ROCKS_RADIA_CONSTANT RadiaVisualizeDirectLightingUpdates = 10u;
ROCKS_RADIA_CONSTANT RadiaVisualizeIndirectLighting = 11u;
ROCKS_RADIA_CONSTANT RadiaVisualizeIndirectLightingUpdates = 12u;
ROCKS_RADIA_CONSTANT RadiaVisualizeRadiosityFrames = 13u;

#undef ROCKS_RADIA_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
