#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 표면 물리 재질 요청이 그린 섹션 하나다(SurfaceMaterialTraceEntry). 답이 올 때까지 LOD나
// 머티리얼이 바뀔 수 있어 그린 때의 값을 적어 둔다.
struct SurfaceMaterialTraceDraw {
    ObjectHandle component;
    uint32 section = 0;
    // 출력 번호마다의 물리 재질이 SurfaceMaterialTraceEntry::physicalMaterials의 어디에 있는지다.
    uint32 firstMaterial = 0;
    uint32 materialCount = 0;
};

} // namespace rocks
