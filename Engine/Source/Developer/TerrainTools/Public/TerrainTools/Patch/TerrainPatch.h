#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Patch/TerrainCirclePatchShape.h>

namespace rocks {

// 지형 하나에 붙은 패치 하나를 지형 정점 공간의 값으로 굳힌 것이다(Docs/Design/Terrain 15.5절).
// TerrainPatchSet이 만든다.
struct TerrainPatch {
    // 컴포넌트의 키(TerrainPatchComponent::PatchKey)와 붙은 edit layer다.
    Guid key;
    Guid layer;
    ObjectHandle component{};
    double priority = 0.0;
    // 값이 0이 아닐 수 있는 정점 모두를 덮는 사각형이다(양 끝 포함).
    TerrainVertexRect vertices;
    TerrainCirclePatchShape circle;
    // 원 안을 이 높이로 만든다(heightmap 값). editVisibility면 쓰지 않는다.
    uint16 height = 0;
    bool editVisibility = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
