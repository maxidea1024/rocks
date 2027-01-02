#pragma once

#include <Base/Types.h>
#include <MeshModelingTools/Tools/EditSkinWeightsFalloff.h>
#include <MeshModelingTools/Tools/EditSkinWeightsMode.h>

namespace rocks::editor {

// 한 획이 처음부터 끝까지 쓰는 값이다(SkinWeightPainter::BeginStroke).
struct SkinWeightStroke {
    EditSkinWeightsMode mode = EditSkinWeightsMode::Add;
    EditSkinWeightsFalloff falloffMode = EditSkinWeightsFalloff::Surface;
    bool isInverted = false;
    // Relax만 본다.
    bool accumulates = false;
    double radius = 1.0;
    double strength = 1.0;
    double falloff = 1.0;
    // Relax는 보지 않는다.
    uint32 bone = 0;
    // 나머지를 줄 본이 없을 때 받는 본이다.
    uint32 remainder = 0;
};

} // namespace rocks::editor
