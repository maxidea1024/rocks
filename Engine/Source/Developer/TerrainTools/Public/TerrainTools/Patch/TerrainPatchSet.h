#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Patch/TerrainPatch.h>

namespace rocks {

class TerrainInfo;
class TerrainPatchImageSource;
class World;

// 지형 하나의 패치를 World에서 읽어 굳힌 목록이다(Docs/Design/Terrain 15.5절 — UE
// ULandscapePatchEditLayer::GetEditLayerRendererStates 대응). 병합과 합성 읽기가 만들어,
// component의 정점마다 패치가 주는 높이와 weight를 묻는다. 만든 뒤에는 World를 보지 않는다. 텍스처
// 패치의 값은 LoadImages로 먼저 푼다.
//
// 사용 예:
//   auto patches = TerrainPatchSet::Collect(world, *info);
//   if (!patches) { return patches.Error(); }
//   const Guid layers[] = {patchLayerGuid};
//   const IntVec2 components[] = {IntVec2(1, 0)};
//   (void)patches.Value().LoadImages(layers, components, TerrainMergeKind::Heightmap);
//   Array<uint32> touching(TerrainAllocator());
//   (void)patches.Value().Touching(patchLayerGuid, IntVec2(1, 0), touching);
//   for (const uint32 patch : touching) {
//       if (patches.Value().AffectsHeights(patch)) {
//           (void)patches.Value().FillHeights(patch, IntVec2(1, 0), heights, alpha);
//       }
//   }
class ROCKS_TERRAINTOOLS_API TerrainPatchSet {
public:
    // 패치에서 높이와 weight를 구하는 식의 버전이다. 식을 바꾸면 올린다. 저장된 지형이 열릴 때 다시
    // 병합된다(15.7절).
    static constexpr uint32 Version = 1;

    TerrainPatchSet(TerrainPatchSet&&) noexcept = default;
    TerrainPatchSet& operator=(TerrainPatchSet&&) noexcept = default;
    TerrainPatchSet(const TerrainPatchSet&) = delete;
    TerrainPatchSet& operator=(const TerrainPatchSet&) = delete;

    // info의 지형에 붙은 유효한 패치를 (우선순위, 키) 순서로 모은다: 켜져 있고, terrain이 그 지형의
    // 주인이고, editLayer가 그 지형의 TerrainPatchLayer인 것이다. 값이 유한하지 않은 패치는
    // Warning을 남기고 뺀다(하나가 지형 전체의 병합을 막지 않는다). 텍스처는
    // TerrainWorldSubsystem::PatchImages에 크기와 해시만 묻고, 묻지 못한 패치는 실패를 적어 넣는다.
    // 게임 스레드에서 부른다. 실패:
    // - 지형 색인, 지형의 주인이나 자리가 없으면 NotFound
    // - 지형의 scale이 0이면 InvalidArgument(Error 로그)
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

    // kind(Heightmap이나 Weightmap 하나)를 병합할 때 패치가 값을 넣는 패치 layer를 out에
    // 담는다(먼저 비운다): 보이고 그 종류의 alpha가 0이 아닌 것이다. 실패는 할당 오류다.
    Result<void> MergedLayers(TerrainMergeKind kind, Array<Guid>& out) const noexcept;

    // place(layer, priority, key, levelInstance만 읽는다)보다 앞서 섞는 패치만 남긴다: place의
    // layer보다 아래의 layer에 붙은 것과, 같은 layer에서 순서가 앞선 것이다. place 자신은 묶음에
    // 없어도 되고, 있으면 빠진다. 그 패치가 놓일 땅을 읽는 데 쓴다(Docs/Design/Terrain 15.9절).
    // 남은 묶음의 행을 component에 적으면 안 된다.
    void KeepBefore(const TerrainPatch& place) noexcept;

    // layers에 붙고 components의 칸에 닿는 텍스처 패치가 kind(Heightmap이나 Weightmap 하나)에 쓰는
    // 텍스처를 푼다. 이미 푼 것은 그대로 둔다. 풀지 못한 텍스처는 하나에 한 번 Warning을 남긴다
    // (TerrainPatchImageSource::ShouldReport). 그 패치는 상태를 모르는 것이 되고(TerrainPatch의
    // heightFailure, weightFailure), 그 텍스처를 쓰는 FillHeights와 FillWeights가 실패한다.
    // Collect할 때의 텍스처 값 소스가 살아 있어야 한다. 게임 스레드에서 부른다. 실패는 할당 오류다.
    Result<void> LoadImages(Span<const Guid> layers, Span<const IntVec2> components,
                            TerrainMergeKind kind) noexcept;

    // 패치가 높이에 쓰는 텍스처를 읽지 못하는 까닭이다. 읽을 수 있거나 쓰지 않으면 None이다.
    ErrorCode HeightTextureFailure(uint32 patch) const noexcept;

    // 패치가 칠 layer paintLayer에 쓰는 텍스처의 것이다.
    ErrorCode WeightTextureFailure(uint32 patch, const AssetId& paintLayer) const noexcept;

    bool AffectsHeights(uint32 patch) const noexcept {
        const TerrainPatch& value = patches_[patch];
        return value.texture ? value.texture->height.HasValue() : !value.editVisibility;
    }

    // 패치가 바꾸는 칠 layer다(구멍 포함). 높이만 바꾸면 비었다.
    Span<const AssetId> PaintLayers(uint32 patch) const noexcept;

    // 칸 component의 정점마다 패치의 높이와 alpha(TerrainAlphaCodec 값)를 채운다. 길이가
    // component의 정점 수가 아니거나 높이를 바꾸지 않는 패치면 InvalidArgument, 텍스처를 풀지
    // 않았으면 NotReady, 풀지 못했으면 그 오류다.
    Result<void> FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                             Span<uint16> alpha) const noexcept;

    // 칸 component의 정점마다 칠 layer paintLayer의 weight와 alpha를 채운다. layerAlpha는 edit
    // layer의 weight alpha이고 정점 alpha에 곱한다. 병합할 때 layer alpha로 다시 곱하지 않는다. 그
    // 칠 layer를 바꾸지 않는 패치면 거짓이고 아무것도 쓰지 않는다. 길이가 다르면
    // InvalidArgument이고, 텍스처의 실패는 FillHeights와 같다.
    Result<bool> FillWeights(uint32 patch, const AssetId& paintLayer, float layerAlpha,
                             IntVec2 component, Span<uint8> weights,
                             Span<uint16> alpha) const noexcept;

    // component에 적힌 패치 행 rows가 지금의 패치와 다르면 다시 병합할 종류를 준다. 맞으면
    // None이다. component는 칸, componentLevel은 그 component가 든 레벨이다. 로드되지 않은 레벨의
    // 패치가 없는 것과, 텍스처를 묻지 못해 상태를 모르는 것은 다름으로 보지 않는다.
    TerrainMergeKind CompareRows(IntVec2 component, ObjectHandle componentLevel,
                                 Span<const TerrainAppliedPatch> rows) const noexcept;

    // merged의 종류를 이 패치들로 병합한 뒤 rows를 그 상태로 고친다. 다른 종류의 상태는 그대로
    // 둔다. 로드되지 않은 레벨의 패치가 이번에 빠졌으면 그 레벨을 missingLevels에 더한다(이미
    // 있으면 더하지 않는다). 실패는 할당 오류이고 rows는 그대로다.
    Result<void> UpdateRows(IntVec2 component, ObjectHandle componentLevel, TerrainMergeKind merged,
                            Array<TerrainAppliedPatch>& rows,
                            Array<AssetId>& missingLevels) const noexcept;

    // rows에 적힌 패치 가운데 로드되지 않은 레벨의 것이 있으면 그 레벨을 levels에 더한다(이미
    // 있으면 더하지 않는다). edit layer나 지형을 새로 만드는 조작이, 옮기지 못한 패치를 알리는 데
    // 쓴다. 실패는 할당 오류다.
    Result<void> AppendUnloadedLevels(Span<const TerrainAppliedPatch> rows,
                                      Array<AssetId>& levels) const noexcept;

private:
    // 로드된 레벨 하나다.
    struct LoadedLevel {
        AssetId level;
        Guid instance;
    };

    // 지형의 패치 layer 하나다.
    struct PatchLayer {
        Guid guid;
        bool visible = true;
        float heightAlpha = 1.0f;
        float weightAlpha = 1.0f;
    };

    explicit TerrainPatchSet(const TerrainInfo& info) noexcept;

    // owner의 패치 layer를 layers_에 모은다.
    Result<void> ReadLayers(World& world, ObjectHandle owner) noexcept;

    bool IsVertexCount(usize count) const noexcept;
    bool Touches(const TerrainPatch& patch, IntVec2 component) const noexcept;
    Result<void> ReadLevels(World& world) noexcept;

    // layer가 읽는 텍스처를 풀고, 풀지 못했으면 알리고 failure에 처음 오류를 둔다.
    Result<void> LoadLayer(const TerrainPatch& patch, TerrainPatchTextureLayer& layer,
                           ErrorCode& failure) noexcept;
    void LoadTexture(TerrainPatchTexture& texture) noexcept;
    Result<void> ReportTexture(const TerrainPatch& patch,
                               const TerrainPatchTexture& texture) noexcept;

    // component의 정점마다 fill(정점 번호, x, y)를 부른다.
    template <class Fill>
    void ForEachVertex(IntVec2 component, Fill&& fill) const noexcept;

    // 지금의 패치 하나를 componentLevel의 component에 적을 행으로 바꾼다.
    static TerrainAppliedPatch MakeRow(const TerrainPatch& patch,
                                       ObjectHandle componentLevel) noexcept;
    bool HasPatch(IntVec2 component, ObjectHandle componentLevel,
                  const TerrainAppliedPatch& row) const noexcept;
    // row의 패치가 정말 없어졌는지다. 거짓이면 레벨이 로드되지 않아 보이지 않을 뿐이다.
    bool IsRemoved(const TerrainAppliedPatch& row) const noexcept;

    Array<TerrainPatch> patches_{TerrainAllocator()};
    Array<PatchLayer> layers_{TerrainAllocator()};
    Array<LoadedLevel> levels_{TerrainAllocator()};
    // 읽지 못했다고 알린 텍스처와 내부 데이터다.
    Array<Guid> reportedTextures_{TerrainAllocator()};
    TerrainPatchImageSource* images_ = nullptr;
    Guid terrainGuid_;
    int32 componentSizeQuads_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
