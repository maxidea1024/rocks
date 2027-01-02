#pragma once

#include "LevelStreamingTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookDerivedEdges.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// DescriptorScene의 Main 레벨을 쿠킹하는 시험 도구다(LevelStreamingCookTests·LevelCellLoadTests·
// LevelTravelLoadTests).
namespace rocks::level_cell_cook_test {

using namespace level_streaming_test;

// 시험 격자의 셀 크기(cm)다. 자리 x = 5100은 5번 칸이다.
inline constexpr int32 CellSize = 1000;

// 쿠킹 한 번의 결과다.
struct CellCook {
    explicit CellCook(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    uint32 Warnings(AssetDiagnosticCode code) const noexcept {
        uint32 count = 0;
        for (const CookDiagnostic& warning : warnings) {
            count += warning.warning && warning.code == code ? 1 : 0;
        }

        return count;
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
    ContentHash contentHash{};
};

struct CellCookOptions {
    // 거짓이면 본문이 패키지 안에 든다(서버 프로필).
    bool sidecar = true;
    // 참이면 그리는 대상(클라이언트)의 프로필이다. HLOD는 이때만 쿠킹한다.
    bool draws = false;
    CookBulkCodec codec = CookBulkCodec::None;
    // 거짓이면 HQ 라이트맵을 쓰지 않는 프로필이다.
    bool highQualityLightmaps = true;
    // null이면 색인의 항목이다.
    const AssetIndexEntry* entry = nullptr;
    // 쿠킹에서 뺀 에셋이다(id 순).
    Span<const AssetId> excluded{};
    // 있으면 패키지와 의존 bulk를 이것으로 쓰고 읽는다(실패 시험).
    PackageSink* sink = nullptr;
    CookDependencyOpener* dependencies = nullptr;
    // 있으면 파생 에셋의 선언을 이 테이블의 거르개로 거른다.
    const CookProcessorTable* processors = nullptr;
    // null이면 쿠커를 더하지 않은 처리기다.
    const LevelCookProcessor* processor = nullptr;
    // 있으면 쿠킹한 본문이 만드는 타입을 받는다(CookContext::bodyTypes).
    Array<TypeId>* bodyTypes = nullptr;
};

inline Result<void> CookMain(DescriptorScene& scene, CellCook& out,
                             const CellCookOptions& options) noexcept {
    const EditorPackageInfo* info = scene.set.Find(FixedId(MainId));
    auto entry = scene.project.index.FindById(FixedId(MainId));
    TargetProfile profile(scene.env.allocator);
    if (info == nullptr || !entry || !profile.id.TryAssign(asset_test::CookedOptions().profileId)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 로더 시험 장면의 매니페스트(프로필 설정·쿠커 버전)와 맞춘다.
    const PackageWriteOptions expected = asset_test::CookedOptions();
    profile.bulkCodec = options.codec;
    profile.highQualityLightmaps = options.highQualityLightmaps;
    if (options.draws) {
        String backend(scene.env.allocator);
        if (!backend.TryAssign("D3D12") || !profile.graphicsBackends.TryPushBack(Move(backend))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(scene.set, opens);
    LevelCookProcessor plain(scene.env.allocator);
    CookContext context;
    context.allocator = &scene.env.allocator;
    context.registry = &scene.set.Registry();
    context.access = scene.set.Registry().OwnerAccess();
    context.package = info->package;
    context.entry = options.entry != nullptr ? options.entry : entry.Value();
    context.index = &scene.project.index;
    context.hooks = &scene.hooks;
    context.profile = &profile;
    context.profileSettings = expected.profileSettings;
    context.cookerVersion = expected.cookerVersion;
    context.bulkSource = info->store;
    context.excluded = options.excluded;
    context.sink = options.sink != nullptr ? options.sink : &out.sink;
    context.sidecar = options.sidecar ? &out.sidecar : nullptr;
    context.failure = &out.failure;
    context.dependencies = options.dependencies != nullptr ? options.dependencies : &opener;
    context.warnings = &out.warnings;
    context.bodyTypes = options.bodyTypes;
    // 저장 태그로 선언한 파생 에셋이다(실행기가 채우는 값과 같다).
    Array<AssetId> derived(scene.env.allocator);
    auto collected =
        CookDerivedEdges(scene.project.index, options.processors, &profile)
            .ForEach(FixedId(MainId), [&](AssetId id) noexcept { return derived.TryPushBack(id); });
    if (!collected) {
        return collected;
    }

    context.derivedAssets = derived.View();
    context.processors = options.processors;
    const LevelCookProcessor& processor = options.processor != nullptr ? *options.processor : plain;
    auto cooked = processor.Cook(context);
    out.contentHash = context.contentHash;
    return cooked;
}

// 시험 격자로 스트리밍을 켠다.
inline bool EnableStreaming(DescriptorScene& scene) noexcept {
    return scene.Settings([](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = CellSize;
    });
}

// 맵 층 목록 끝에 층을 더한다.
inline bool AddMapLayer(DescriptorScene& scene, uint64 layer, int32 priority) noexcept {
    bool added = false;
    return scene.Settings([&](WorldStreamingSettings& value) noexcept {
        WorldLayerEntry entry(scene.env.allocator);
        entry.priority = priority;
        added = entry.layer.TryAssign(FixedId(layer), "").IsOk() &&
                value.layers.TryPushBack(Move(entry)).IsOk();
    }) && added;
}

// location에 점 하나인 T Actor다.
template <class T>
ObjectHandle PointActor(DescriptorScene& scene, const Vec3d& location) noexcept {
    const ObjectHandle actor = scene.Spawn<T>();
    return !actor.IsNull() &&
                   !scene.AddScene<world_fixture::SaveComponent>(actor, location, true).IsNull()
               ? actor
               : ObjectHandle{};
}

// 셀 Actor에 싣는 편집 소스 payload다.
inline constexpr uint8 CellPayload[] = {0x11, 0x12};

// 쿠킹 byte가 에디터 byte에서 판 byte를 뺀 payload인 쿠커다.
class CellPayloadCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteU32(static_cast<uint32>(input.row->bytes.Size()));
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        const Span<const uint8> bytes = input.row->bytes;
        return bytes.Size() <= 1 ? Result<void>::Success()
                                 : out.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }
};

inline bool AddPayload(DescriptorScene& scene, ObjectHandle actor,
                       Span<const uint8> payload) noexcept {
    auto component = scene.world->AddComponent<world_fixture::CookedPayloadComponent>(actor);
    return component &&
           Done(scene.world->With<world_fixture::CookedPayloadComponent>(
               component.Value(), [&](world_fixture::CookedPayloadComponent& value) noexcept {
                   return value.payload.TryAppend(payload).IsOk();
               }));
}

} // namespace rocks::level_cell_cook_test
