#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

class TerrainInfo;
class TerrainPatchImageSource;
class TerrainTexturePatch;
struct TerrainPatch;

// 텍스처 패치를 읽을 지형이다.
struct TerrainPatchTextureContext {
    const TerrainInfo& info;
    // 지형 정점 공간 → world다. scale은 0이 아니다.
    const Transform& frame;
    // 텍스처의 크기와 해시를 묻는 곳이다. null이면 텍스처를 읽는 패치의 값은 NotReady다.
    TerrainPatchImageSource* images = nullptr;
};

// patch를 지형 정점 공간의 값으로 굳혀 out의 texture, vertices, 상태, 실패에 담는다(Docs/Design/
// Terrain 15.5절 — UE ULandscapeTexturePatch::GetCommonShaderParams). out의 layer와 priority는 먼저
// 정해 둔다. 텍스처는 풀지 않는다. 지형을 바꾸지 않는 패치면 거짓이다. 텍스처의 크기를 모르면
// out의 실패에 그 오류가 들고 성공한다.
//
// 오류: 값이 유한하지 않으면 InvalidArgument, 할당 실패.
Result<bool> ReadTerrainTexturePatch(const TerrainPatchTextureContext& context,
                                     const TerrainTexturePatch& patch, TerrainPatch& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
