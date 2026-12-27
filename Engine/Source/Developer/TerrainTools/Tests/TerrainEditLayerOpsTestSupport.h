#pragma once

// edit layer 조작 시험 공용 틀이다(Docs/Design/Terrain 10장 TN2d2a2·TN2d2b1·TN2d2a3 — 에디터 데이터
// 빌드): 세 layer 지형 장면, 기록 sink(실패·Busy 주입), 기록 적용(undo·redo), 항목·이름·객체 확인
// 함수. TerrainEditLayerOpsTests·TerrainEditLayerClearTests·TerrainEditLayerLifetimeTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/EditObjects.h>
#include <Object/ObjectIdentity.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainChangeSwap.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"
#include "TerrainTestCollisionSource.h"
#include "TerrainTestSplineMeshes.h"
#include "TerrainTestSplineModulation.h"

namespace rocks::test::terrain_edit_layer_ops {

inline constexpr int32 OpsQuads = TerrainSizing::DefaultComponentSizeQuads;
inline constexpr int32 OpsSide = OpsQuads + 1;
inline constexpr usize OpsVertices = static_cast<usize>(OpsSide) * OpsSide;
inline constexpr uint64 OpsTerrainHigh = 0x6f70736c61796572ull;
inline constexpr uint64 OpsLayerHigh = 0x6564697473746163ull;
inline constexpr uint64 OpsPaintLow = 0x7061696e746c6179ull;
inline constexpr usize OpsLayerCount = 3;
inline constexpr usize OpsBase = 0;
inline constexpr usize OpsSplines = 1;
inline constexpr usize OpsUpper = 2;
inline constexpr uint16 OpsBaseHeight = 33768;
inline constexpr uint16 OpsUpperHeight = 33068;
inline constexpr float OpsHalfAlpha = 0.5f;
inline constexpr float OpsOutsideAlpha = 1.5f;
inline constexpr float OpsBelowHeightAlpha = -1.5f;
inline constexpr float OpsNegativeWeightAlpha = -0.5f;
// 칠한 장면의 weight 값이다(구멍은 칠한 곳 255).
inline constexpr uint8 OpsGrassWeight = 200;
inline constexpr uint8 OpsRockWeight = 100;
inline constexpr uint8 OpsHoleWeight = 255;
// 모르는 Clear 대상 마커 bit다.
inline constexpr uint8 OpsUnknownClearTarget = 8;
// 기록 sink가 실패를 내지 않는 자리다.
inline constexpr usize OpsNeverFail = NumericLimits<usize>::Max();
// Clear 바꿔 넣기의 component당 기록 수(Removed·Added)와 region 장면의 component 수(주인·
// region)다.
inline constexpr usize OpsRecordsPerComponent = 2;
inline constexpr usize OpsClearComponents = 2;
// Upper에 두는 height alpha 값이다(아무 값 — Clear가 건드리지 않는지 본다).
inline constexpr uint16 OpsUpperHeightAlpha = 0x8002;
// 병합 weight를 읽지 못했거나 지형 안에서 값이 고르지 않다.
inline constexpr int32 OpsMergedWeightFailed = -1;
// Create 한 번의 component당 기록 수(Added)다.
inline constexpr usize OpsCreateRecordsPerComponent = 1;
// 진행 중 편집을 시작하지 않는다.
inline constexpr usize OpsNeverBusy = NumericLimits<usize>::Max();
// Create 이름 규칙 시험의 만들기 수와 대소문자만 다른 이름을 요청한 차례다.
inline constexpr usize OpsCreateSteps = 5;
inline constexpr usize OpsCaseOnlyStep = 2;

constexpr Guid OpsTerrainGuid() noexcept {
    return Guid{OpsTerrainHigh, 1};
}

constexpr Guid OpsLayerGuid(usize index) noexcept {
    return Guid{OpsLayerHigh, static_cast<uint64>(index) + 1};
}

constexpr Guid OpsMissingGuid() noexcept {
    return Guid{OpsLayerHigh, 0xffff};
}

// 칠 layer id다(rock < grass < sand 순 — asset id 정렬 시험).
inline constexpr AssetId OpsRock = AssetId{Guid{0x1000000000000001ull, OpsPaintLow}};
inline constexpr AssetId OpsGrass = AssetId{Guid{0x2000000000000002ull, OpsPaintLow}};
inline constexpr AssetId OpsSand = AssetId{Guid{0x3000000000000003ull, OpsPaintLow}};

const char* const OpsLayerNames[OpsLayerCount] = {"Base", "Splines", "Upper"};

// 칠 layer가 없는 장면의 섞기 값 소스다(부르면 NotFound).
class OpsNoPaintLayers final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        (void)layerInfo;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// weight 평면 하나를 value로 더한다(withAlpha면 alpha 평면도 — alpha 1·섞기).
inline void OpsAddWeights(TerrainEditLayerData& layer, const AssetId& layerInfo, uint8 value,
                          usize vertexCount, bool withAlpha) noexcept {
    auto weights = layer.TryAddWeights(layerInfo, vertexCount);
    if (!weights) {
        platform::Fatal("Terrain layer ops test weights could not be added");
    }

    for (uint8& weight : weights.Value()->weights) {
        weight = value;
    }

    if (withAlpha) {
        if (!weights.Value()->alpha.TryResize(vertexCount)) {
            platform::Fatal("Terrain layer ops test weight alpha could not be added");
        }

        for (uint16& alpha : weights.Value()->alpha) {
            alpha = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend);
        }
    }
}

// component 편집 소스다(layer마다 고른 높이 — spline layer는 중립). painted면 Base에 grass,
// Upper에 grass·rock(alpha 평면)·구멍 weight를 둔다.
inline TerrainComponentEditData OpsEditData(usize layerCount, bool painted = false) noexcept {
    auto created = TerrainComponentEditData::TryCreate(OpsQuads);
    if (!created) {
        platform::Fatal("Terrain layer ops test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    for (usize index = 0; index < layerCount; ++index) {
        auto layer = data.TryAddLayer(OpsLayerGuid(index));
        if (!layer) {
            platform::Fatal("Terrain layer ops test layer data could not be added");
        }

        uint16 height = TerrainHeightCodec::DefaultHeight;
        if (index == OpsBase) {
            height = OpsBaseHeight;
        } else if (index == OpsUpper) {
            height = OpsUpperHeight;
        }

        for (uint16& value : layer.Value()->heights) {
            value = height;
        }

        if (painted && index == OpsBase) {
            OpsAddWeights(*layer.Value(), OpsGrass, OpsGrassWeight, data.VertexCount(), false);
        }

        if (painted && index == OpsUpper) {
            OpsAddWeights(*layer.Value(), OpsGrass, OpsGrassWeight, data.VertexCount(), false);
            OpsAddWeights(*layer.Value(), OpsRock, OpsRockWeight, data.VertexCount(), true);
            OpsAddWeights(*layer.Value(), EngineTerrainHoleLayerId, OpsHoleWeight,
                          data.VertexCount(), false);
        }
    }

    return data;
}

// 지형 주인의 칠 layer 설정 하나다(targetLayers 항목 — 이름과 layer info id. 빈 id는 이름만
// 있는 자리다 — 구멍 이름이면 사용 테이블이 엔진 구멍 layer로 채운다).
struct OpsTargetLayer {
    const char* name = nullptr;
    AssetId layerInfo{};
};

// OpsSpawnTerrain이 놓은 객체다.
struct OpsSpawned {
    ObjectHandle owner{};
    ObjectHandle component{};
    ObjectHandle layers[OpsLayerCount] = {};
};

// world에 지형 주인 하나(component 하나)와 edit layer layerCount개(Base 표준·Splines spline·Upper
// 표준 순)를 놓는다(OpsScene과 에디터 레벨 World 시험 — Docs/Design/Terrain 5.7절 TN2d4c3).
// painted면 칠 weight를 두고(OpsEditData), targets는 FinishSpawning 전에 주인 targetLayers에
// 넣는다(칠 layer 사용 테이블 — TerrainInfo::LayerAt). 이름은 names로 만든다(world Registry의 이름
// pool). terrainGuid는 지형 마커다(지형 둘을 놓는 시험이 바꾼다). level은 놓을 레벨이다(null이면
// persistent level — 에디터 레벨 세션 시험은 열린 레벨을 넘겨 레벨 패키지에 둔다). 끝에 만들기의
// 병합 예약을 비운다(world에 지형 색인이 없으면 NotFound). 실패해도 그때까지 놓은 객체는 out에
// 있다.
// actor(지연 spawn 중인 proxy)에 sectionBase base 칸의 충돌 짝을 더한다(만들기와 같은 짝 —
// Docs/Design/Terrain 4.6절 5). 짝은 proxy 원점 칸에만 두므로 상대 자리는 기본 0 그대로다.
inline Result<void> OpsAddCollisionPair(World& world, ObjectHandle actor, IntVec2 base) noexcept {
    auto added = world.AddComponent<TerrainCollisionComponent>(actor);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return world.With<TerrainCollisionComponent>(
        added.Value(),
        [&](TerrainCollisionComponent& value) noexcept { value.sectionBase = base; });
}

inline Result<void> OpsSpawnTerrain(World& world, NamePool& names, usize layerCount, bool painted,
                                    Span<const OpsTargetLayer> targets, OpsSpawned& out,
                                    const Guid& terrainGuid = OpsTerrainGuid(),
                                    ObjectHandle level = {}) noexcept {
    Allocator& objects = world.Objects().ObjectAllocator();
    SpawnParams params;
    params.level = level;
    auto spawned = world.SpawnActorDeferred<Terrain>(params);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    out.owner = spawned.Value();
    const ObjectHandle owner = out.owner;
    if (auto set = world.With<TerrainProxy>(
            owner,
            [&](TerrainProxy& proxy) noexcept -> Result<void> {
                proxy.terrainGuid = terrainGuid;
                proxy.componentSizeQuads = OpsQuads;
                proxy.subsectionSizeQuads = OpsQuads;
                proxy.numSubsections = 1;
                for (const OpsTargetLayer& target : targets) {
                    auto name = names.TryIntern(target.name);
                    if (!name) {
                        return Result<void>::Failure(name.Error());
                    }

                    TerrainTargetLayerSettings settings(objects);
                    if (target.layerInfo != AssetId{}) {
                        if (auto assigned =
                                settings.layerInfo.TryAssign(target.layerInfo, StringView());
                            !assigned) {
                            return assigned;
                        }
                    }

                    if (auto inserted = proxy.targetLayers.Insert(name.Value(), Move(settings));
                        !inserted) {
                        return Result<void>::Failure(inserted.Error());
                    }
                }

                return Result<void>::Success();
            });
        !set) {
        return set;
    }

    auto added = world.AddComponent<TerrainComponent>(owner);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    out.component = added.Value();
    const ObjectHandle component = out.component;
    if (auto set = world.With<TerrainComponent>(
            component,
            [&](TerrainComponent& value) noexcept -> Result<void> {
                value.sectionBase = IntVec2{0, 0};
                return value.SetEditData(OpsEditData(layerCount, painted));
            });
        !set) {
        return set;
    }

    if (auto paired = OpsAddCollisionPair(world, owner, IntVec2{0, 0}); !paired) {
        return paired;
    }

    if (auto finished = world.FinishSpawning(owner); !finished) {
        return finished;
    }

    for (usize index = 0; index < layerCount; ++index) {
        if (index == OpsSplines) {
            auto made = world.Objects().NewObject<TerrainSplineLayer>(
                world.Access(), ObjectTypeIdOf<TerrainSplineLayer>(), owner, OpsLayerNames[index]);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            out.layers[index] = made.Value().Handle();
        } else {
            auto made = world.Objects().NewObject<TerrainStandardLayer>(
                world.Access(), ObjectTypeIdOf<TerrainStandardLayer>(), owner,
                OpsLayerNames[index]);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            out.layers[index] = made.Value().Handle();
        }

        auto interned = names.TryIntern(OpsLayerNames[index]);
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        const Name name = interned.Value();
        if (auto set = world.With<TerrainEditLayer>(out.layers[index],
                                                    [&](TerrainEditLayer& layer) noexcept {
                                                        layer.guid = OpsLayerGuid(index);
                                                        layer.name = name;
                                                    });
            !set) {
            return set;
        }

        auto linked = world.With<Terrain>(owner, [&](Terrain& terrain) noexcept {
            return world.Objects().AddReference(world.Access(), owner, terrain.editLayers,
                                                out.layers[index]);
        });
        if (!linked) {
            return linked;
        }
    }

    // 만들기·component 등록의 예약을 비운다(시험은 조작의 예약만 본다).
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    TerrainMergeBatch batch;
    return subsystem->TakeMergeRequests(terrainGuid, batch);
}

// 지연 spawn한 region(FinishSpawning 전)을 OpsTerrainGuid 지형의 오른쪽 칸 (1, 0) region으로
// 채운다: proxy 값과 component 하나(OpsEditData — handle은 component). 기록 Spawn의 준비 단계도
// 쓴다(Docs/Design/Terrain 5.7절 TN2d5 시험).
inline Result<void> OpsFillRegion(World& world, ObjectHandle region, usize layerCount, bool painted,
                                  ObjectHandle& component) noexcept {
    const IntVec2 base{OpsQuads, 0};
    if (auto set = world.With<TerrainProxy>(region,
                                            [&](TerrainProxy& proxy) noexcept {
                                                proxy.terrainGuid = OpsTerrainGuid();
                                                proxy.sectionBase = base;
                                                proxy.componentSizeQuads = OpsQuads;
                                                proxy.subsectionSizeQuads = OpsQuads;
                                                proxy.numSubsections = 1;
                                            });
        !set) {
        return set;
    }

    auto added = world.AddComponent<TerrainComponent>(region);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    component = added.Value();
    if (auto set = world.With<TerrainComponent>(
            component,
            [&](TerrainComponent& value) noexcept -> Result<void> {
                value.sectionBase = base;
                return value.SetEditData(OpsEditData(layerCount, painted));
            });
        !set) {
        return set;
    }

    return OpsAddCollisionPair(world, region, base);
}

// world에 OpsSpawnTerrain 지형(OpsTerrainGuid)의 region 하나를 오른쪽 칸 (1, 0)에 놓는다(component
// 하나 — OpsEditData). root는 원점에 두므로 에디터 데이터 빌드의 등록 맞추기가 옮기고 재저장
// 목록에 넣는다(Docs/Design/Terrain 5.7절 TN2d5 시험). level은 OpsSpawnTerrain과 같다. 끝에
// 병합 예약을 비운다(지형 색인이 없으면 NotFound). 실패해도 그때까지 놓은 handle은 region·
// component에 있다.
inline Result<void> OpsSpawnRegion(World& world, usize layerCount, bool painted,
                                   ObjectHandle& region, ObjectHandle& component,
                                   ObjectHandle level = {}) noexcept {
    SpawnParams params;
    params.level = level;
    auto spawned = world.SpawnActorDeferred<TerrainRegion>(params);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    region = spawned.Value();
    // 에디터가 만드는 region처럼 주인의 공유 값을 갖는다. 주인이 없으면 기본값 그대로다.
    const auto* const owners = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        owners != nullptr ? owners->FindInfo(OpsTerrainGuid()) : nullptr;
    if (info != nullptr && !info->Owner().IsNull()) {
        auto shared = world.With<TerrainRegion>(region, [&](TerrainRegion& target) noexcept {
            return world.With<Terrain>(info->Owner(), [&](Terrain& source) noexcept {
                return AssignTerrainSharedProperties(world, source, target);
            });
        });
        if (!shared) {
            return shared;
        }
    }

    if (auto filled = OpsFillRegion(world, region, layerCount, painted, component); !filled) {
        return filled;
    }

    if (auto finished = world.FinishSpawning(region); !finished) {
        return finished;
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    TerrainMergeBatch batch;
    return subsystem->TakeMergeRequests(OpsTerrainGuid(), batch);
}

// 지형 장면이다: 주인 하나(component 하나)와 edit layer layerCount개(Base 표준·Splines
// spline·Upper 표준 순). painted면 칠 weight를 두고(OpsEditData), withRegion이면 오른쪽 칸(1, 0)에
// component 하나를 가진 region을 둔다. withNames가 거짓이면 World Registry에 이름 pool이 없다.
struct OpsScene {
    explicit OpsScene(usize layerCount = OpsLayerCount, bool painted = false,
                      bool withRegion = false, bool withNames = true,
                      rocks::config::ConfigContext* settings = nullptr,
                      Span<const OpsTargetLayer> targets = {}) noexcept
        : fixture(WorldKind::Editor, true, withNames, settings) {
        if (!fixture.Ready()) {
            return;
        }

        ready = Spawn(layerCount, painted, targets).IsOk() &&
                (!withRegion || SpawnRegion(layerCount, painted).IsOk());
    }

    Result<void> SpawnRegion(usize layerCount, bool painted) noexcept {
        return OpsSpawnRegion(*fixture.world, layerCount, painted, region, regionComponent);
    }

    Result<void> Spawn(usize layerCount, bool painted,
                       Span<const OpsTargetLayer> targets = {}) noexcept {
        OpsSpawned spawned;
        Result<void> made =
            OpsSpawnTerrain(*fixture.world, fixture.names, layerCount, painted, targets, spawned);
        owner = spawned.owner;
        component = spawned.component;
        for (usize index = 0; index < OpsLayerCount; ++index) {
            layers[index] = spawned.layers[index];
        }

        return made;
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }

    // 조작이 지형 전체 병합(높이·weight)을 예약했는지 보고 예약을 비운다.
    bool TakeFullMerge() noexcept {
        TerrainMergeBatch batch;
        if (!Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch)) {
            return false;
        }

        return batch.full == (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    }

    bool HasMerge() noexcept {
        return Subsystem().HasMergeRequests(OpsTerrainGuid());
    }

    // editLayers의 GUID 순서다.
    void Order(Array<Guid>& out) noexcept {
        out.Clear();
        CHECK(GetWorld().With<Terrain>(owner, [&](Terrain& terrain) noexcept {
            for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
                CHECK(GetWorld().With<TerrainEditLayer>(
                    terrain.editLayers[index],
                    [&](TerrainEditLayer& layer) noexcept { CHECK(out.TryPushBack(layer.guid)); }));
            }
        }));
    }

    template <class Read>
    void ReadLayer(usize index, Read&& read) noexcept {
        CHECK(GetWorld().With<TerrainEditLayer>(layers[index], read));
    }

    template <class Change>
    void ChangeLayer(usize index, Change&& change) noexcept {
        CHECK(GetWorld().With<TerrainEditLayer>(layers[index], change));
    }

    void SetLocked(usize index, bool locked) noexcept {
        ChangeLayer(index, [&](TerrainEditLayer& layer) noexcept { layer.locked = locked; });
    }

    // 지형 병합 예약 종류를 보고 예약을 비운다(없으면 None).
    TerrainMergeKind TakeMergeKinds() noexcept {
        TerrainMergeBatch batch;
        if (!Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch)) {
            return TerrainMergeKind::None;
        }

        return batch.full;
    }

    // component의 layer 항목 사본이다(시험 실패면 빈 항목).
    TerrainEditLayerData Entry(ObjectHandle target, usize layer) noexcept {
        TerrainEditLayerData copy;
        CHECK(GetWorld().With<TerrainComponent>(target, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            const TerrainEditLayerData* found = value.EditData()->FindLayer(OpsLayerGuid(layer));
            REQUIRE(found != nullptr);
            auto cloned = found->TryClone();
            REQUIRE(cloned);
            copy = Move(cloned.Value());
        }));
        return copy;
    }

    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    bool ready = false;
    ObjectHandle owner{};
    ObjectHandle component{};
    ObjectHandle region{};
    ObjectHandle regionComponent{};
    ObjectHandle layers[OpsLayerCount] = {};
};

// 기록한 layer 항목 하나다(data는 Removed의 뺀 항목·Added의 넣은 항목 사본).
struct OpsRecordedEntry {
    ObjectHandle component{};
    Guid layerGuid;
    TerrainLayerEntryChange change = TerrainLayerEntryChange::Added;
    usize position = 0;
    bool hasData = false;
    TerrainEditLayerData data;
};

// layer 항목 기록을 사본으로 모으는 sink다. failAt번째 기록(0부터)에서 Cancelled를 내고, 예산은
// budget이다. 구조 함수는 기본 구현(생성·Discard)을 부르고 수를 세며, failCreate·failDestroy면
// Cancelled다. 없애기는 에디터 sink처럼 GC 안전 지점이 아니면 Busy다. busyAfter번째 기록을 받은 뒤
// busyTarget 필드 busyField의 InteractiveEdit를 시작해 뒤 EditObjects가 Busy가 되게 한다(목록 쓰기
// 실패 주입).
class OpsRecordingSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        ++rectChanges;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        if (calls++ == failAt) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        OpsRecordedEntry recorded;
        recorded.component = entry.component;
        recorded.layerGuid = entry.layerGuid;
        recorded.change = entry.change;
        recorded.position = entry.position;
        const TerrainEditLayerData* data =
            entry.change == TerrainLayerEntryChange::Removed ? entry.removed : entry.added;
        if (data != nullptr) {
            auto cloned = data->TryClone();
            if (!cloned) {
                return Result<void>::Failure(cloned.Error());
            }

            recorded.hasData = true;
            recorded.data = Move(cloned.Value());
        }

        if (auto pushed = entries.TryPushBack(Move(recorded)); !pushed) {
            return pushed;
        }

        if (calls - 1 == busyAfter) {
            StartBusy();
        }

        return Result<void>::Success();
    }

    usize SnapshotBudgetBytes() const noexcept override {
        return budget;
    }

    Result<ObjectHandle> CreateSubobject(World& world, ObjectHandle outer, TypeId type,
                                         StringView name) noexcept override {
        ++creates;
        if (failCreate) {
            return Result<ObjectHandle>::Failure(ErrorCode::Cancelled);
        }

        return TerrainChangeSink::CreateSubobject(world, outer, type, name);
    }

    Result<void> DestroySubobjects(World& world,
                                   Span<const ObjectHandle> objects) noexcept override {
        destroys += objects.Size();
        if (failDestroy) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        // 에디터 sink(Strata DestroySubobjectsRecorded)처럼 GC 안전 지점을 먼저 본다(component
        // Borrow를 쥔 채 부르면 Busy).
        if (auto safe = world.Objects().CheckCollectSafepoint(world.Access()); !safe) {
            return safe;
        }

        return TerrainChangeSink::DestroySubobjects(world, objects);
    }

    void StartBusy() noexcept {
        busySteps[0] = PathStep{busyField};
        busyTargets[0] = busyTarget;
        busyItems[0] = {PropertyPath{Span<const PathStep>(busySteps)}, EditChangeKind::Interactive};
        auto begun = InteractiveEdit::Begin(busyWorld->Objects(), busyWorld->Access(),
                                            {busyTargets, busyItems, EditOrigin::Tool});
        CHECK(begun);
        if (begun) {
            busy = Move(begun.Value());
        }
    }

    Array<OpsRecordedEntry> entries{TerrainAllocator()};
    usize failAt = OpsNeverFail;
    usize calls = 0;
    usize budget = OpsNeverFail;
    usize rectChanges = 0;
    usize creates = 0;
    usize destroys = 0;
    bool failCreate = false;
    bool failDestroy = false;
    usize busyAfter = OpsNeverBusy;
    World* busyWorld = nullptr;
    ObjectHandle busyTarget{};
    Guid busyField{};
    PathStep busySteps[1] = {};
    ObjectHandle busyTargets[1] = {};
    EditItem busyItems[1] = {};
    InteractiveEdit busy;
};

inline bool OpsSameEntry(const TerrainEditLayerData& left,
                         const TerrainEditLayerData& right) noexcept {
    if (left.layerGuid != right.layerGuid || left.heights.Size() != right.heights.Size() ||
        left.heightAlpha.Size() != right.heightAlpha.Size() ||
        left.weights.Size() != right.weights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.heights.Size(); ++index) {
        if (left.heights[index] != right.heights[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.heightAlpha.Size(); ++index) {
        if (left.heightAlpha[index] != right.heightAlpha[index]) {
            return false;
        }
    }

    for (usize plane = 0; plane < left.weights.Size(); ++plane) {
        const TerrainEditLayerWeights& a = left.weights[plane];
        const TerrainEditLayerWeights& b = right.weights[plane];
        if (a.layerInfo != b.layerInfo || a.weights.Size() != b.weights.Size() ||
            a.alpha.Size() != b.alpha.Size()) {
            return false;
        }

        for (usize index = 0; index < a.weights.Size(); ++index) {
            if (a.weights[index] != b.weights[index]) {
                return false;
            }
        }

        for (usize index = 0; index < a.alpha.Size(); ++index) {
            if (a.alpha[index] != b.alpha[index]) {
                return false;
            }
        }
    }

    return true;
}

// 기록을 5.5절 멱등 규칙으로 적용한다(undo는 뒤에서부터, redo는 앞에서부터 —
// TerrainApplyLayerEntry, 5.7절 TN2d4 TerrainRectChangeStep과 같은 순서).
inline void OpsApplyEntries(World& world, const OpsRecordingSink& sink, bool undo) noexcept {
    const usize count = sink.entries.Size();
    const TerrainRecordDirection direction =
        undo ? TerrainRecordDirection::Undo : TerrainRecordDirection::Redo;
    for (usize step = 0; step < count; ++step) {
        const OpsRecordedEntry& entry = sink.entries[undo ? count - 1 - step : step];
        TerrainLayerEntryRecord record;
        record.component = entry.component;
        record.layerGuid = entry.layerGuid;
        record.change = entry.change;
        record.position = entry.position;
        const TerrainEditLayerData* content = entry.hasData ? &entry.data : nullptr;
        if (entry.change == TerrainLayerEntryChange::Removed) {
            record.removed = content;
        } else {
            record.added = content;
        }

        CHECK(world.With<TerrainComponent>(entry.component, [&](TerrainComponent& value) noexcept {
            TerrainComponentEditData* data = value.EditData();
            REQUIRE(data != nullptr);
            CHECK(TerrainApplyLayerEntry(*data, record, direction));
        }));
    }
}

// 칠 layer 섞기 값 테이블이다(grass·rock·sand는 섞기 없음, 구멍 layer).
class OpsPaintTable final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        if (layerInfo != OpsGrass && layerInfo != OpsRock && layerInfo != OpsSand &&
            layerInfo != EngineTerrainHoleLayerId) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out = TerrainPaintLayerBlend{};
        out.layerInfo = layerInfo;
        out.hole = layerInfo == EngineTerrainHoleLayerId;
        return Result<void>::Success();
    }
};

// component의 layer 항목에 value로 채운 height alpha 평면을 둔다.
inline void OpsSetHeightAlpha(World& world, ObjectHandle target, usize layer,
                              uint16 value) noexcept {
    CHECK(world.With<TerrainComponent>(target, [&](TerrainComponent& component) noexcept {
        TerrainComponentEditData* data = component.EditData();
        REQUIRE(data != nullptr);
        auto position = data->FindLayerIndex(OpsLayerGuid(layer));
        REQUIRE(position);
        TerrainEditLayerData& entry = data->layers[position.Value()];
        REQUIRE(entry.heightAlpha.TryResize(OpsVertices));
        for (uint16& alpha : entry.heightAlpha) {
            alpha = value;
        }
    }));
}

inline TerrainEditLayerData OpsCloneEntry(const TerrainEditLayerData& entry) noexcept {
    auto cloned = entry.TryClone();
    if (!cloned) {
        platform::Fatal("Terrain layer ops test entry could not be cloned");
    }

    return Move(cloned.Value());
}

// 높이를 모두 height로 바꾼 사본이다(기대 항목).
inline TerrainEditLayerData OpsWithHeights(const TerrainEditLayerData& entry,
                                           uint16 height) noexcept {
    TerrainEditLayerData copy = OpsCloneEntry(entry);
    for (uint16& value : copy.heights) {
        value = height;
    }

    return copy;
}

// layerInfo 평면을 뺀 사본이다(기대 항목).
inline TerrainEditLayerData OpsWithoutWeights(const TerrainEditLayerData& entry,
                                              const AssetId& layerInfo) noexcept {
    TerrainEditLayerData copy = OpsCloneEntry(entry);
    for (usize plane = 0; plane < copy.weights.Size(); ++plane) {
        if (copy.weights[plane].layerInfo == layerInfo) {
            if (!copy.weights.TryRemoveAt(plane)) {
                platform::Fatal("Terrain layer ops test weights could not be removed");
            }

            break;
        }
    }

    return copy;
}

// 처리한 병합 weight다(지형 전체가 한 값이어야 한다 — 평면이 없으면 0, 읽지 못했거나 값이
// 고르지 않으면 OpsMergedWeightFailed와 시험 실패).
inline int32 OpsMergedWeight(World& world, const AssetId& layerInfo) noexcept {
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    CHECK(edit);
    Array<uint8> merged(TerrainAllocator());
    auto sized = merged.TryResize(OpsVertices);
    CHECK(sized);
    if (!edit || !sized) {
        return OpsMergedWeightFailed;
    }

    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    auto read = edit.Value().Data().ReadMergedWeights(layerInfo, whole, merged.View());
    CHECK(read);
    if (!read) {
        return OpsMergedWeightFailed;
    }

    for (const uint8 value : merged) {
        if (value != merged[0]) {
            CHECK(value == merged[0]);
            return OpsMergedWeightFailed;
        }
    }

    return merged[0];
}

inline bool OpsHasWeights(const TerrainEditLayerData& entry, const AssetId& layerInfo) noexcept {
    return entry.FindWeights(layerInfo) != nullptr;
}

inline bool OpsAllHeights(const TerrainEditLayerData& entry, uint16 height) noexcept {
    for (const uint16 value : entry.heights) {
        if (value != height) {
            return false;
        }
    }

    return !entry.heights.IsEmpty();
}

inline bool OpsSameOrder(const Array<Guid>& order, const Guid (&expected)[OpsLayerCount]) noexcept {
    if (order.Size() != OpsLayerCount) {
        return false;
    }

    for (usize index = 0; index < OpsLayerCount; ++index) {
        if (order[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 질의가 실패하면 거부 값 밖의 마커다(시험 실패로 남는다).
inline constexpr TerrainEditLayerRefusal OpsQueryFailed =
    static_cast<TerrainEditLayerRefusal>(0xff);

template <class Query>
TerrainEditLayerRefusal OpsRefusal(Query&& query) noexcept {
    auto refusal = query();
    CHECK(refusal);
    return refusal ? refusal.Value() : OpsQueryFailed;
}

inline bool OpsSameHeights(const Array<uint16>& left, const Array<uint16>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

inline Guid OpsEditLayersField() noexcept {
    for (const FieldSchema& schema : GeneratedType<Terrain>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == StringView("editLayers")) {
            return schema.id;
        }
    }

    return Guid{};
}

// TerrainEditLayer 필드 id다(없으면 0 id — 시험이 먼저 본다).
inline Guid OpsLayerField(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<TerrainEditLayer>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

inline bool OpsWarned(TerrainTestLogs& logs, const char* prefix) noexcept {
    return logs.LastToolWarning().StartsWith(StringView(prefix), StringComparison::CaseSensitive);
}

// 주인 editLayers에서 guid인 layer handle이다(없으면 null과 시험 실패).
inline ObjectHandle OpsFindLayer(World& world, ObjectHandle owner, const Guid& guid) noexcept {
    ObjectHandle found{};
    CHECK(world.With<Terrain>(owner, [&](Terrain& terrain) noexcept {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            const ObjectHandle handle = terrain.editLayers[index];
            auto layerGuid = world.With<TerrainEditLayer>(
                handle, [](TerrainEditLayer& layer) noexcept { return layer.guid; });
            if (layerGuid && layerGuid.Value() == guid) {
                found = handle;
            }
        }
    }));
    CHECK(!found.IsNull());
    return found;
}

// 객체 이름이 expected인지다.
inline bool OpsObjectNamed(World& world, ObjectHandle object, const char* expected) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        return false;
    }

    return name.View() == StringView(expected);
}

// layer 이름 토큰의 표시 글이 expected와 byte까지 같은지다.
inline bool OpsLayerNameText(World& world, ObjectHandle layer, const char* expected) noexcept {
    auto name = world.With<TerrainEditLayer>(
        layer, [](TerrainEditLayer& value) noexcept { return value.name; });
    NamePool* pool = world.Objects().Names();
    if (!name || pool == nullptr) {
        return false;
    }

    auto lease = pool->Acquire(name.Value());
    return lease && lease.Value().View() == StringView(expected);
}

// component의 layer 항목 수다(읽지 못하면 0과 시험 실패).
inline usize OpsEntryCount(World& world, ObjectHandle component) noexcept {
    usize count = 0;
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        count = value.EditData()->layers.Size();
    }));
    return count;
}

// component의 guid 항목 사본과 자리다(없으면 found 거짓).
struct OpsFoundEntry {
    bool found = false;
    usize position = 0;
    TerrainEditLayerData data;
};

inline OpsFoundEntry OpsEntryOf(World& world, ObjectHandle component, const Guid& guid) noexcept {
    OpsFoundEntry result;
    CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        auto position = value.EditData()->FindLayerIndex(guid);
        if (!position) {
            return;
        }

        result.found = true;
        result.position = position.Value();
        result.data = OpsCloneEntry(value.EditData()->layers[position.Value()]);
    }));
    return result;
}

// 중립 항목(높이 32768·평면 없음)인지다.
inline bool OpsIsNeutral(const TerrainEditLayerData& entry) noexcept {
    return entry.heights.Size() == OpsVertices &&
           OpsAllHeights(entry, TerrainHeightCodec::DefaultHeight) && entry.heightAlpha.IsEmpty() &&
           entry.weights.IsEmpty();
}

// owner의 직계 Inner에 object가 있는지다(레벨 저장이 모으는 집합 — CollectInners).
inline bool OpsIsInner(World& world, ObjectHandle owner, ObjectHandle object) noexcept {
    Array<ObjectHandle> inners(TerrainAllocator());
    CHECK(world.Objects().CollectInners(world.Access(), owner, InnerOrder::Direct, inners));
    for (const ObjectHandle inner : inners) {
        if (inner == object) {
            return true;
        }
    }

    return false;
}

inline bool OpsNameTaken(World& world, ObjectHandle owner, const char* name) noexcept {
    auto taken = world.Objects().IsNameTaken(world.Access(), owner, StringView(name));
    CHECK(taken);
    return taken && taken.Value();
}

// 장면의 지형이 그대로인지 본다: editLayers 순서, component마다 항목 수, 병합 예약 없음.
inline void OpsCheckUnchanged(OpsScene& scene, const Array<Guid>& order, usize ownerEntries,
                              usize regionEntries) noexcept {
    Array<Guid> now(TerrainAllocator());
    scene.Order(now);
    REQUIRE(now.Size() == order.Size());
    for (usize index = 0; index < order.Size(); ++index) {
        CHECK(now[index] == order[index]);
    }

    CHECK(OpsEntryCount(scene.GetWorld(), scene.component) == ownerEntries);
    if (!scene.regionComponent.IsNull()) {
        CHECK(OpsEntryCount(scene.GetWorld(), scene.regionComponent) == regionEntries);
    }

    CHECK(!scene.HasMerge());
}

} // namespace rocks::test::terrain_edit_layer_ops
#endif
