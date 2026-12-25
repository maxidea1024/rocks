#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Patch/TerrainCirclePatchShape.h>
#include <TerrainTools/Patch/TerrainTexturePatchValue.h>

namespace rocks {

// 지형 하나에 붙은 패치 하나를 지형 정점 공간의 값으로 굳힌 것이다(Docs/Design/Terrain 15.5절).
// TerrainPatchSet이 만든다.
struct TerrainPatch {
    // 컴포넌트의 키(TerrainPatchComponent::PatchKey)와 붙은 edit layer다.
    Guid key;
    Guid layer;
    ObjectHandle component{};
    // 패치가 든 레벨과 그 에셋, 레벨 인스턴스다. 저장한 적 없는 레벨은 에셋이 비었다.
    ObjectHandle levelObject{};
    AssetId level;
    Guid levelInstance;
    double priority = 0.0;
    // 값이 0이 아닐 수 있는 정점 모두를 덮는 사각형이다(양 끝 포함).
    TerrainVertexRect vertices;
    // 텍스처 패치의 값이다. null이면 원 패치이고 circle, height, editVisibility를 읽는다.
    UniquePtr<TerrainTexturePatchValue> texture;
    TerrainCirclePatchShape circle;
    // 원 안을 이 높이로 만든다(heightmap 값). editVisibility면 쓰지 않는다.
    uint16 height = 0;
    bool editVisibility = false;
    // 병합에 넣는 값의 해시다(15.7절). 0이면 그 종류를 바꾸지 않는다.
    ContentHash heightState;
    ContentHash weightState;
    // 텍스처를 묻거나 풀지 못해(TerrainPatchSet::LoadImages) 상태를 모르는 까닭이다. None이면 안다.
    ErrorCode heightFailure = ErrorCode::None;
    ErrorCode weightFailure = ErrorCode::None;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
