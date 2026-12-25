#pragma once

#include <Base/Types.h>

// Mesh 렌더러 원소의 LOD 값 필드다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.2절 — lodLevel·lodBias, 각 binding은 lodLevelBinding·lodBiasBinding).
namespace rocks {

enum class PlumeMeshLodField : uint8 {
    Level = 0,
    Bias = 1
};

} // namespace rocks
