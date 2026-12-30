#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/AssetId.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../EditorFramework/Tests/ShellCommandletTestSupport.h"
#include "../Private/RenderTargets/TerrainTargetPixels.h"
#include "../Private/RenderTargets/TerrainTargetRequest.h"
#include "../Private/RenderTargets/TerrainTargetTransfer.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainTargetMemoryStore.h"

// 열린 레벨의 지형과 메모리의 render target 사이에서 주고받는 장면이다(Docs/Design/Terrain 17.8절).
namespace rocks::test::terrain_editor::target_support {

using namespace service_support;
using graphics::PixelFormat;
using shell_commandlet_test::CommandletCapture;

inline constexpr StringView TargetPath = "/Game/Textures/RT_Terrain";
inline constexpr StringView OtherTargetPath = "/Game/Textures/RT_Other";
inline constexpr AssetId TargetId{Guid{0x7274746572726131ull, 1}};
inline constexpr AssetId OtherTargetId{Guid{0x7274746572726131ull, 2}};
inline constexpr StringView TargetTerrain = "Alps";
// 끝나지 않는 요청을 가리는 프레임 수다.
inline constexpr int32 TargetMaxFrames = 32;
// 왼쪽 위에 component를 더한 지형의 한 변이다.
inline constexpr int32 TargetWideSide = 2 * OpsQuads + 1;

struct TargetScene : ServiceTerrainScene {
    explicit TargetScene(AssetEnv& env) noexcept
        : ServiceTerrainScene(env), capture(env.allocator),
          transfer(service, store, capture.output) {
    }

    // 지형 하나와 render target 에셋 둘이 있는 열린 레벨이다. isWide면 지형의 최소 정점이
    // (-OpsQuads, -OpsQuads)다.
    bool StartTargets(AssetEnv& env, bool isWide = false) noexcept {
        const uint8 gray[] = {0};
        if (!Start(env, true) || !Register() || !OpenLevel() ||
            !MakeLayerInfo(ServiceGrassPath, OpsGrass,
                           TerrainLayerBlendMethod::FinalWeightBlending) ||
            !MakeLayerInfo(ServiceRockPath, OpsRock,
                           TerrainLayerBlendMethod::FinalWeightBlending) ||
            !MakeTexture(TargetPath, TargetId, IntVec2(1, 1), gray) ||
            !MakeTexture(OtherTargetPath, OtherTargetId, IntVec2(1, 1), gray) ||
            !SpawnTerrain(false)) {
            return false;
        }

        const auto labeled =
            GetWorld().With<TerrainProxy>(spawned.owner, [](TerrainProxy& proxy) noexcept {
                return proxy.SetLabel(TargetTerrain);
            });
        return labeled && (!isWide || Widen()) && Merge();
    }

    bool Widen() noexcept {
        const IntVec2 keys[] = {IntVec2(-1, 0), IntVec2(-1, -1), IntVec2(0, -1)};
        return AddCells(keys);
    }

    bool AddCells(Span<const IntVec2> keys) noexcept {
        auto unrecorded = History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        Array<ObjectHandle> added(level.allocator);
        return unrecorded && AddTerrainComponents(GetWorld(), OpsTerrainGuid(), keys, sink, added);
    }

    // 모든 정점의 병합을 끝낸다.
    bool Merge() noexcept {
        if (!Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                TerrainMergeKind::Weightmap)) {
            return false;
        }

        // 직접 넣은 예약은 병합 처리기가 스스로 알아보지 않는다.
        TerrainEditorMerge* merge = service.Find(GetWorld());
        auto unrecorded = History().BeginUnrecorded();
        return merge != nullptr && unrecorded && merge->ProcessPending() && !HasMerge();
    }

    static TerrainTargetRequest Request(TerrainTargetOperation operation, StringView layer = {},
                                        StringView paint = {},
                                        StringView target = TargetPath) noexcept {
        TerrainTargetRequest request;
        request.operation = operation;
        CHECK(request.target.TryAssign(target) && request.layer.TryAssign(layer) &&
              request.paint.TryAssign(paint));
        return request;
    }

    void Update() noexcept {
        transfer.Update(
            {.levels = level.levels.Get(), .assets = &level.base.session, .isTryout = isTryout});
    }

    // 요청을 넣고 끝날 때까지 돌린다. 까닭 없이 끝났으면 참이다.
    bool Run(TerrainTargetRequest&& request) noexcept {
        capture.Clear();
        CHECK(transfer.Start(Move(request)));
        for (int32 frame = 0; frame < TargetMaxFrames && transfer.IsBusy(); ++frame) {
            Update();
        }

        CHECK(!transfer.IsBusy());
        return Succeeded();
    }

    // 결과를 썼는지다. 까닭만 있으면 실패다.
    bool Succeeded() const noexcept {
        return !capture.out.IsEmpty();
    }

    bool Said(StringView text) const noexcept {
        return capture.err.View().Contains(text, StringComparison::CaseSensitive);
    }

    TerrainHeightImage Heights(usize layer) noexcept {
        TerrainHeightImage image;
        CHECK(ReadTerrainLayerHeights(GetWorld(), OpsTerrainGuid(), OpsLayerGuid(layer), image));
        return image;
    }

    TerrainHeightImage MergedHeights() noexcept {
        TerrainHeightImage image;
        CHECK(ReadTerrainMergedHeights(GetWorld(), OpsTerrainGuid(), image));
        return image;
    }

    TerrainWeightImage Weights(usize layer, const AssetId& layerInfo) noexcept {
        TerrainWeightImage image;
        CHECK(ReadTerrainLayerWeights(GetWorld(), OpsTerrainGuid(), OpsLayerGuid(layer), layerInfo,
                                      image));
        return image;
    }

    // 자리마다 다른 값이다. 자리나 방향이 틀리면 드러난다.
    template <class TSample>
    static TerrainSampleImage<TSample> Pattern(int32 width, int32 height, uint32 first,
                                               uint32 step) noexcept {
        TerrainSampleImage<TSample> image;
        image.size = {.width = width, .height = height};
        CHECK(image.values.TryResize(image.size.Count()));
        for (usize index = 0; index < image.values.Size(); ++index) {
            image.values[index] = static_cast<TSample>(first + index * step);
        }

        return image;
    }

    // image를 render target에 담는다. 크기가 같아야 한다.
    void Fill(MemoryTarget& target, const TerrainHeightImage& image,
              TerrainHeightChannels channels = TerrainHeightChannels::RedGreen) noexcept {
        CHECK(EncodeTerrainHeights(image, target.shape.format, channels, target.bytes));
    }

    void Fill(MemoryTarget& target, const TerrainWeightImage& image) noexcept {
        CHECK(EncodeTerrainWeights(image, target.shape.format, target.bytes));
    }

    static TerrainHeightImage
    HeightsOf(const MemoryTarget& target,
              TerrainHeightChannels channels = TerrainHeightChannels::RedGreen) noexcept {
        TerrainHeightImage image;
        const TerrainTargetImage source = target.Image();
        CHECK(DecodeTerrainHeights(source, source.size, channels, image));
        return image;
    }

    static TerrainWeightImage WeightsOf(const MemoryTarget& target) noexcept {
        TerrainWeightImage image;
        const TerrainTargetImage source = target.Image();
        CHECK(DecodeTerrainWeights(source, source.size, image));
        return image;
    }

    MemoryTargetStore store;
    CommandletCapture capture;
    TerrainTargetTransfer transfer;
    bool isTryout = false;
};

template <class TSample>
bool IsSame(const TerrainSampleImage<TSample>& left,
            const TerrainSampleImage<TSample>& right) noexcept {
    if (!(left.size == right.size) || left.values.Size() != right.values.Size()) {
        return false;
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        if (left.values[index] != right.values[index]) {
            return false;
        }
    }

    return left.IsValid();
}

// 겹치는 곳은 inside의 값이고 나머지는 outside의 값인지다. outside가 null이면 0이다.
template <class TSample>
bool IsPlaced(const TerrainSampleImage<TSample>& image, const TerrainSampleImage<TSample>& inside,
              const TerrainSampleImage<TSample>* outside) noexcept {
    const auto at = [](const TerrainSampleImage<TSample>& from, int32 x, int32 y) noexcept {
        return from.values[static_cast<usize>(y) * static_cast<usize>(from.size.width) +
                           static_cast<usize>(x)];
    };
    for (int32 y = 0; y < image.size.height; ++y) {
        for (int32 x = 0; x < image.size.width; ++x) {
            const bool isInside = x < inside.size.width && y < inside.size.height;
            const TSample expected = isInside             ? at(inside, x, y)
                                     : outside != nullptr ? at(*outside, x, y)
                                                          : TSample{0};
            if (at(image, x, y) != expected) {
                return false;
            }
        }
    }

    return image.IsValid();
}

} // namespace rocks::test::terrain_editor::target_support

#endif // ROCKS_WITH_EDITOR_DATA
