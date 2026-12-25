#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Patch/TerrainPatch.h>

namespace rocks {

class TerrainInfo;
class World;

// 지형 하나의 패치를 World에서 읽어 굳힌 목록이다(Docs/Design/Terrain 15.5절 — UE
// ULandscapePatchEditLayer::GetEditLayerRendererStates 대응). 병합과 합성 읽기가 만들어,
// component의 정점마다 패치가 주는 높이와 weight를 묻는다. 만든 뒤에는 World를 보지 않는다.
//
// 사용 예:
//   auto patches = TerrainPatchSet::Collect(world, *info);
//   if (!patches) { return patches.Error(); }
//   Array<uint32> touching(TerrainAllocator());
//   (void)patches.Value().Touching(patchLayerGuid, IntVec2(1, 0), touching);
//   for (const uint32 patch : touching) {
//       if (patches.Value().AffectsHeights(patch)) {
//           (void)patches.Value().FillHeights(patch, IntVec2(1, 0), heights, alpha);
//       }
//   }
class ROCKS_TERRAINTOOLS_API TerrainPatchSet {
public:
    TerrainPatchSet(TerrainPatchSet&&) noexcept = default;
    TerrainPatchSet& operator=(TerrainPatchSet&&) noexcept = default;
    TerrainPatchSet(const TerrainPatchSet&) = delete;
    TerrainPatchSet& operator=(const TerrainPatchSet&) = delete;

    // info의 지형에 붙은 유효한 패치를 (우선순위, 키) 순서로 모은다: 켜져 있고, terrain이 그 지형의
    // 주인이고, editLayer가 그 지형의 TerrainPatchLayer인 것이다. 게임 스레드에서 부른다. 실패:
    // - 지형 색인, 지형의 주인이나 자리가 없으면 NotFound
    // - 지형의 scale이 0이거나 패치의 값이 유한하지 않으면 InvalidArgument(Error 로그)
    // - 객체를 빌리지 못하면 그 오류, 할당 실패는 OutOfMemory
    static Result<TerrainPatchSet> Collect(World& world, const TerrainInfo& info) noexcept;

    usize PatchCount() const noexcept {
        return patches_.Size();
    }

    // index는 PatchCount()보다 작아야 한다.
    const TerrainPatch& PatchAt(usize index) const noexcept {
        return patches_[index];
    }

    // layer에 붙고 칸 component에 닿는 패치의 번호를 섞는 순서로 out에 담는다(먼저 비운다). 실패는
    // 할당 오류다.
    Result<void> Touching(const Guid& layer, IntVec2 component, Array<uint32>& out) const noexcept;

    bool AffectsHeights(uint32 patch) const noexcept {
        return !patches_[patch].editVisibility;
    }

    // 패치가 바꾸는 칠 layer다(구멍 포함). 높이만 바꾸면 비었다.
    Span<const AssetId> PaintLayers(uint32 patch) const noexcept;

    // 칸 component의 정점마다 패치의 높이와 alpha(TerrainAlphaCodec 값)를 채운다. 길이가
    // component의 정점 수가 아니거나 높이를 바꾸지 않는 패치면 InvalidArgument다.
    Result<void> FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                             Span<uint16> alpha) const noexcept;

    // 칸 component의 정점마다 칠 layer paintLayer의 weight와 alpha를 채운다. layerAlpha는 edit
    // layer의 weight alpha이고 정점 alpha에 곱한다. 병합할 때 layer alpha로 다시 곱하지 않는다. 그
    // 칠 layer를 바꾸지 않는 패치면 거짓이고 아무것도 쓰지 않는다. 길이가 다르면 InvalidArgument다.
    Result<bool> FillWeights(uint32 patch, const AssetId& paintLayer, float layerAlpha,
                             IntVec2 component, Span<uint8> weights,
                             Span<uint16> alpha) const noexcept;

private:
    explicit TerrainPatchSet(int32 componentSizeQuads) noexcept;

    bool IsVertexCount(usize count) const noexcept;

    Array<TerrainPatch> patches_{TerrainAllocator()};
    int32 componentSizeQuads_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
