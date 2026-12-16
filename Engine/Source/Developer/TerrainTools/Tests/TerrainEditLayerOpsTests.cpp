// edit layer 목록·속성 조작 시험이다(Docs/Design/Terrain 5.5절 TN2d2 세부·10장 TN2d2a2 — 에디터
// 데이터 빌드): 메뉴 거부 질의(로그 없음)와 조작 거부(Warning 하나·바뀐 것 없음), 입력 오류(Error),
// Reorder 원소 쓰기와 undo·redo(참조 기록), Rename 규칙(자기 이름·대소문자·None), alpha 경계, 빼기
// 표지 정렬 자리, 잠긴 layer가 섞인 Show Only·Show All, 병합 예약 종류, 조작 뒤 묶음 열기와 처리
// 결과 = 직접 병합, 진행 중 편집의 Busy, editLayers 불변식 위반(Error). Clear(TN2d2b1): 거부와
// 이유 글, 대상 표지마다 지운 항목, 주인·region component, 항목 바꿔 넣기 기록과 되돌리기·다시
// 적용, sink 실패, 예산 Warning, 병합 예약 종류, 처리한 병합 weight, 변화 없는 길의 Busy.
// Create·Delete(TN2d2a3): 거부 질의와 이유 글, 종류 입력 오류, 이름 규칙(UE
// GenerateUniqueLayerName)·객체 이름, 주인·region component의 중립 항목과 기록, Delete 기록과
// 되돌리기, 예산 Warning, sink 기록·구조 함수 실패, 목록 쓰기 실패 뒤 되돌림, Busy, 편집 원천 없음·
// 불변식 위반, 이름 pool 없음, 기록하지 않는 sink의 Discard(CollectInners에서 빠짐).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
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
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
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

namespace rocks::test::terrain_edit_layer_ops_tests_file {

namespace {

constexpr int32 OpsQuads = TerrainSizing::DefaultComponentSizeQuads;
constexpr int32 OpsSide = OpsQuads + 1;
constexpr usize OpsVertices = static_cast<usize>(OpsSide) * OpsSide;
constexpr uint64 OpsTerrainHigh = 0x6f70736c61796572ull;
constexpr uint64 OpsLayerHigh = 0x6564697473746163ull;
constexpr uint64 OpsPaintLow = 0x7061696e746c6179ull;
constexpr usize OpsLayerCount = 3;
constexpr usize OpsBase = 0;
constexpr usize OpsSplines = 1;
constexpr usize OpsUpper = 2;
constexpr uint16 OpsBaseHeight = 33768;
constexpr uint16 OpsUpperHeight = 33068;
constexpr float OpsHalfAlpha = 0.5f;
constexpr float OpsOutsideAlpha = 1.5f;
constexpr float OpsBelowHeightAlpha = -1.5f;
constexpr float OpsNegativeWeightAlpha = -0.5f;
// 칠한 장면의 weight 값이다(구멍은 칠한 곳 255).
constexpr uint8 OpsGrassWeight = 200;
constexpr uint8 OpsRockWeight = 100;
constexpr uint8 OpsHoleWeight = 255;
// 모르는 Clear 대상 표지 bit다.
constexpr uint8 OpsUnknownClearTarget = 8;
// 기록 sink가 실패를 내지 않는 자리다.
constexpr usize OpsNeverFail = NumericLimits<usize>::Max();
// Clear 바꿔 넣기의 component당 기록 수(Removed·Added)와 region 장면의 component 수(주인·
// region)다.
constexpr usize OpsRecordsPerComponent = 2;
constexpr usize OpsClearComponents = 2;
// Upper에 두는 height alpha 값이다(아무 값 — Clear가 건드리지 않는지 본다).
constexpr uint16 OpsUpperHeightAlpha = 0x8002;
// 병합 weight를 읽지 못했거나 지형 안에서 값이 고르지 않다.
constexpr int32 OpsMergedWeightFailed = -1;
// Create 한 번의 component당 기록 수(Added)다.
constexpr usize OpsCreateRecordsPerComponent = 1;
// 진행 중 편집을 시작하지 않는다.
constexpr usize OpsNeverBusy = NumericLimits<usize>::Max();
// Create 이름 규칙 시험의 만들기 수와 대소문자만 다른 이름을 요청한 차례다.
constexpr usize OpsCreateSteps = 5;
constexpr usize OpsCaseOnlyStep = 2;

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
constexpr AssetId OpsRock = AssetId{Guid{0x1000000000000001ull, OpsPaintLow}};
constexpr AssetId OpsGrass = AssetId{Guid{0x2000000000000002ull, OpsPaintLow}};
constexpr AssetId OpsSand = AssetId{Guid{0x3000000000000003ull, OpsPaintLow}};

const char* const OpsLayerNames[OpsLayerCount] = {"Base", "Splines", "Upper"};

// 칠 layer가 없는 장면의 섞기 값 원천이다(부르면 NotFound).
class OpsNoPaintLayers final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        (void)layerInfo;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// weight 평면 하나를 value로 더한다(withAlpha면 alpha 평면도 — alpha 1·섞기).
void OpsAddWeights(TerrainEditLayerData& layer, const AssetId& layerInfo, uint8 value,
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

// component 편집 원천이다(layer마다 고른 높이 — spline layer는 중립). painted면 Base에 grass,
// Upper에 grass·rock(alpha 평면)·구멍 weight를 둔다.
TerrainComponentEditData OpsEditData(usize layerCount, bool painted = false) noexcept {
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

// 지형 장면이다: 주인 하나(component 하나)와 edit layer layerCount개(Base 표준·Splines
// spline·Upper 표준 순). painted면 칠 weight를 두고(OpsEditData), withRegion이면 오른쪽 칸(1, 0)에
// component 하나를 가진 region을 둔다. withNames가 거짓이면 World Registry에 이름 pool이 없다.
struct OpsScene {
    explicit OpsScene(usize layerCount = OpsLayerCount, bool painted = false,
                      bool withRegion = false, bool withNames = true) noexcept
        : fixture(WorldKind::Editor, true, withNames) {
        if (!fixture.Ready()) {
            return;
        }

        ready = Spawn(layerCount, painted).IsOk() &&
                (!withRegion || SpawnRegion(layerCount, painted).IsOk());
    }

    Result<void> SpawnRegion(usize layerCount, bool painted) noexcept {
        World& world = *fixture.world;
        auto spawned = world.SpawnActorDeferred<TerrainRegion>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        region = spawned.Value();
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

        regionComponent = added.Value();
        if (auto set = world.With<TerrainComponent>(
                regionComponent,
                [&](TerrainComponent& value) noexcept -> Result<void> {
                    value.sectionBase = base;
                    return value.SetEditData(OpsEditData(layerCount, painted));
                });
            !set) {
            return set;
        }

        if (auto finished = world.FinishSpawning(region); !finished) {
            return finished;
        }

        TerrainMergeBatch batch;
        return Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch);
    }

    Result<void> Spawn(usize layerCount, bool painted) noexcept {
        World& world = *fixture.world;
        auto spawned = world.SpawnActorDeferred<Terrain>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        owner = spawned.Value();
        if (auto set = world.With<TerrainProxy>(owner,
                                                [](TerrainProxy& proxy) noexcept {
                                                    proxy.terrainGuid = OpsTerrainGuid();
                                                    proxy.componentSizeQuads = OpsQuads;
                                                    proxy.subsectionSizeQuads = OpsQuads;
                                                    proxy.numSubsections = 1;
                                                });
            !set) {
            return set;
        }

        auto added = world.AddComponent<TerrainComponent>(owner);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        component = added.Value();
        if (auto set = world.With<TerrainComponent>(
                component,
                [&](TerrainComponent& value) noexcept -> Result<void> {
                    value.sectionBase = IntVec2{0, 0};
                    return value.SetEditData(OpsEditData(layerCount, painted));
                });
            !set) {
            return set;
        }

        if (auto finished = world.FinishSpawning(owner); !finished) {
            return finished;
        }

        for (usize index = 0; index < layerCount; ++index) {
            if (index == OpsSplines) {
                auto made = world.Objects().NewObject<TerrainSplineLayer>(
                    world.Access(), ObjectTypeIdOf<TerrainSplineLayer>(), owner,
                    OpsLayerNames[index]);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                layers[index] = made.Value().Handle();
            } else {
                auto made = world.Objects().NewObject<TerrainStandardLayer>(
                    world.Access(), ObjectTypeIdOf<TerrainStandardLayer>(), owner,
                    OpsLayerNames[index]);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                layers[index] = made.Value().Handle();
            }

            const Name name = fixture.Intern(OpsLayerNames[index]);
            if (auto set = world.With<TerrainEditLayer>(layers[index],
                                                        [&](TerrainEditLayer& layer) noexcept {
                                                            layer.guid = OpsLayerGuid(index);
                                                            layer.name = name;
                                                        });
                !set) {
                return set;
            }

            auto linked = world.With<Terrain>(owner, [&](Terrain& terrain) noexcept {
                return world.Objects().AddReference(world.Access(), owner, terrain.editLayers,
                                                    layers[index]);
            });
            if (!linked) {
                return linked;
            }
        }

        // 만들기·component 등록의 예약을 비운다(시험은 조작의 예약만 본다).
        TerrainMergeBatch batch;
        return Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch);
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

bool OpsSameEntry(const TerrainEditLayerData& left, const TerrainEditLayerData& right) noexcept {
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

// 기록을 5.5절 멱등 규칙으로 적용한다(undo는 뒤에서부터 — Added 빼기·Removed 넣기, redo는
// 앞에서부터 — Removed 빼기·Added 넣기, added null은 중립 항목). TN2d4 TerrainRectChangeStep이
// 할 일을 시험 쪽에서 한다.
void OpsApplyEntries(World& world, const OpsRecordingSink& sink, bool undo) noexcept {
    const usize count = sink.entries.Size();
    for (usize step = 0; step < count; ++step) {
        const OpsRecordedEntry& entry = sink.entries[undo ? count - 1 - step : step];
        const bool insert = undo ? entry.change == TerrainLayerEntryChange::Removed
                                 : entry.change == TerrainLayerEntryChange::Added;
        CHECK(world.With<TerrainComponent>(entry.component, [&](TerrainComponent& value) noexcept {
            TerrainComponentEditData* data = value.EditData();
            REQUIRE(data != nullptr);
            const bool present = data->FindLayerIndex(entry.layerGuid).IsOk();
            if (insert && !present && entry.hasData) {
                auto cloned = entry.data.TryClone();
                REQUIRE(cloned);
                CHECK(data->TryInsertLayer(entry.position, Move(cloned.Value())));
            } else if (insert && !present) {
                // added null은 중립 항목이다(Create — 높이 32768·평면 없음).
                REQUIRE(entry.change == TerrainLayerEntryChange::Added);
                TerrainEditLayerData neutral;
                neutral.layerGuid = entry.layerGuid;
                REQUIRE(neutral.heights.TryResize(data->VertexCount()));
                for (uint16& height : neutral.heights) {
                    height = TerrainHeightCodec::DefaultHeight;
                }

                CHECK(data->TryInsertLayer(entry.position, Move(neutral)));
            } else if (!insert && present) {
                CHECK(data->TryRemoveLayer(entry.layerGuid));
            }
        }));
    }
}

// 칠 layer 섞기 값 표다(grass·rock은 섞기 없음, 구멍 layer).
class OpsPaintTable final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        if (layerInfo != OpsGrass && layerInfo != OpsRock &&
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
void OpsSetHeightAlpha(World& world, ObjectHandle target, usize layer, uint16 value) noexcept {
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

TerrainEditLayerData OpsCloneEntry(const TerrainEditLayerData& entry) noexcept {
    auto cloned = entry.TryClone();
    if (!cloned) {
        platform::Fatal("Terrain layer ops test entry could not be cloned");
    }

    return Move(cloned.Value());
}

// 높이를 모두 height로 바꾼 사본이다(기대 항목).
TerrainEditLayerData OpsWithHeights(const TerrainEditLayerData& entry, uint16 height) noexcept {
    TerrainEditLayerData copy = OpsCloneEntry(entry);
    for (uint16& value : copy.heights) {
        value = height;
    }

    return copy;
}

// layerInfo 평면을 뺀 사본이다(기대 항목).
TerrainEditLayerData OpsWithoutWeights(const TerrainEditLayerData& entry,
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
int32 OpsMergedWeight(World& world, const AssetId& layerInfo) noexcept {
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

bool OpsHasWeights(const TerrainEditLayerData& entry, const AssetId& layerInfo) noexcept {
    return entry.FindWeights(layerInfo) != nullptr;
}

bool OpsAllHeights(const TerrainEditLayerData& entry, uint16 height) noexcept {
    for (const uint16 value : entry.heights) {
        if (value != height) {
            return false;
        }
    }

    return !entry.heights.IsEmpty();
}

bool OpsSameOrder(const Array<Guid>& order, const Guid (&expected)[OpsLayerCount]) noexcept {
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

// 질의가 실패하면 거부 값 밖의 표지다(시험 실패로 남는다).
constexpr TerrainEditLayerRefusal OpsQueryFailed = static_cast<TerrainEditLayerRefusal>(0xff);

template <class Query>
TerrainEditLayerRefusal OpsRefusal(Query&& query) noexcept {
    auto refusal = query();
    CHECK(refusal);
    return refusal ? refusal.Value() : OpsQueryFailed;
}

bool OpsSameHeights(const Array<uint16>& left, const Array<uint16>& right) noexcept {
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

Guid OpsEditLayersField() noexcept {
    for (const FieldSchema& schema : GeneratedType<Terrain>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == StringView("editLayers")) {
            return schema.id;
        }
    }

    return Guid{};
}

// TerrainEditLayer 필드 id다(없으면 0 id — 시험이 먼저 본다).
Guid OpsLayerField(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<TerrainEditLayer>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

bool OpsWarned(TerrainTestLogs& logs, const char* prefix) noexcept {
    return logs.LastToolWarning().StartsWith(StringView(prefix), StringComparison::CaseSensitive);
}

// 주인 editLayers에서 guid인 layer handle이다(없으면 null과 시험 실패).
ObjectHandle OpsFindLayer(World& world, ObjectHandle owner, const Guid& guid) noexcept {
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
bool OpsObjectNamed(World& world, ObjectHandle object, const char* expected) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        return false;
    }

    return name.View() == StringView(expected);
}

// layer 이름 토큰의 표시 글이 expected와 byte까지 같은지다.
bool OpsLayerNameText(World& world, ObjectHandle layer, const char* expected) noexcept {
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
usize OpsEntryCount(World& world, ObjectHandle component) noexcept {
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

OpsFoundEntry OpsEntryOf(World& world, ObjectHandle component, const Guid& guid) noexcept {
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
bool OpsIsNeutral(const TerrainEditLayerData& entry) noexcept {
    return entry.heights.Size() == OpsVertices &&
           OpsAllHeights(entry, TerrainHeightCodec::DefaultHeight) && entry.heightAlpha.IsEmpty() &&
           entry.weights.IsEmpty();
}

// owner의 직계 Inner에 object가 있는지다(레벨 저장이 모으는 집합 — CollectInners).
bool OpsIsInner(World& world, ObjectHandle owner, ObjectHandle object) noexcept {
    Array<ObjectHandle> inners(TerrainAllocator());
    CHECK(world.Objects().CollectInners(world.Access(), owner, InnerOrder::Direct, inners));
    for (const ObjectHandle inner : inners) {
        if (inner == object) {
            return true;
        }
    }

    return false;
}

bool OpsNameTaken(World& world, ObjectHandle owner, const char* name) noexcept {
    auto taken = world.Objects().IsNameTaken(world.Access(), owner, StringView(name));
    CHECK(taken);
    return taken && taken.Value();
}

// 장면의 지형이 그대로인지 본다: editLayers 순서, component마다 항목 수, 병합 예약 없음.
void OpsCheckUnchanged(OpsScene& scene, const Array<Guid>& order, usize ownerEntries,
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

} // namespace

// 질의는 UE 메뉴 규칙의 거부 값을 순서대로 내고 로그를 남기지 않는다.
TEST(Terrain_EditLayerOpsQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto refusal = [](auto&& query) noexcept { return OpsRefusal(query); };

    CHECK(refusal([&] { return CanDeleteTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanReorderTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanSetTerrainEditLayerVisibility(world, terrain, base); }) ==
          TerrainEditLayerRefusal::None);
    CHECK(refusal([&] { return CanCollapseAllTerrainEditLayers(world, terrain); }) ==
          TerrainEditLayerRefusal::None);

    // 이름: 자기 이름·대소문자만 다른 이름도 NameExists, 새 이름은 None.
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper,
                                               scene.fixture.Intern("Upper"));
          }) == TerrainEditLayerRefusal::NameExists);
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("base"));
          }) == TerrainEditLayerRefusal::NameExists);
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, upper,
                                               scene.fixture.Intern("Hills"));
          }) == TerrainEditLayerRefusal::None);

    // alpha: spline은 지원하지 않고, Visibility 대상은 표준 layer도 지원하지 않는다.
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, splines,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Visibility);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Weightmap);
          }) == TerrainEditLayerRefusal::None);

    // Collapse: 첫 layer, 받는 spline이 합치기를 받지 않음, spline → Base는 된다.
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::FirstLayer);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, upper); }) ==
          TerrainEditLayerRefusal::CannotBeCollapsedAway);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::None);

    // 잠금: 위(지워질) layer, 아래(받는) layer, 그 밖의 잠금 거부.
    scene.SetLocked(OpsSplines, true);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::TopLocked);
    // alpha 미지원은 잠금보다 먼저다.
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, splines,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::AlphaUnsupported);
    scene.SetLocked(OpsSplines, false);
    scene.SetLocked(OpsBase, true);
    CHECK(refusal([&] { return CanCollapseTerrainEditLayer(world, terrain, splines); }) ==
          TerrainEditLayerRefusal::BottomLocked);
    CHECK(refusal([&] { return CanCollapseAllTerrainEditLayers(world, terrain); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanDeleteTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanReorderTerrainEditLayer(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] { return CanSetTerrainEditLayerVisibility(world, terrain, base); }) ==
          TerrainEditLayerRefusal::Locked);
    CHECK(refusal([&] {
              return CanSetTerrainEditLayerAlpha(world, terrain, base,
                                                 TerrainToolTargetType::Heightmap);
          }) == TerrainEditLayerRefusal::Locked);
    // 잠금이 이름 겹침보다 먼저다.
    CHECK(refusal([&] {
              return CanRenameTerrainEditLayer(world, terrain, base, scene.fixture.Intern("Upper"));
          }) == TerrainEditLayerRefusal::Locked);

    // 없는 GUID는 NotFound다.
    auto missing = CanDeleteTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(!scene.HasMerge());
}

// layer 하나뿐이면 지우기·합치기가 거부된다.
TEST(Terrain_EditLayerOpsSingleLayer) {
    OpsScene scene(1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    CHECK(OpsRefusal([&] { return CanDeleteTerrainEditLayer(world, scene.owner, base); }) ==
          TerrainEditLayerRefusal::LastLayer);
    CHECK(OpsRefusal([&] { return CanCollapseTerrainEditLayer(world, scene.owner, base); }) ==
          TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(OpsRefusal([&] { return CanCollapseAllTerrainEditLayers(world, scene.owner); }) ==
          TerrainEditLayerRefusal::NotEnoughLayers);
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 조작 거부는 InvalidArgument와 Warning 하나이고 아무것도 바꾸지 않는다. 거부 값이 없는 입력
// 오류는 Error 하나다.
TEST(Terrain_EditLayerOpsRefusals) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, splines, upper};
    uint32 warnings = 0;
    uint32 errors = 0;
    // reason이 있으면 거부(Warning — 이유 글이 그 글로 시작한다), 없으면 입력 오류(Error)다.
    const auto refused = [&](const Result<bool>& result, const char* reason) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        const bool warning = reason != nullptr;
        warnings += warning ? 1 : 0;
        errors += warning ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (warning) {
            CHECK(OpsWarned(scene.logs, reason));
        }
    };

    scene.SetLocked(OpsBase, true);
    scene.SetLocked(OpsSplines, true);
    refused(ReorderTerrainEditLayer(world, terrain, base, OpsUpper),
            "Cannot reorder a locked edit layer (terrain ");
    refused(RenameTerrainEditLayer(world, terrain, base, scene.fixture.Intern("Hills")),
            "Cannot rename a locked edit layer (terrain ");
    refused(SetTerrainEditLayerVisible(world, terrain, base, false),
            "Cannot change the visibility of a locked edit layer (terrain ");
    refused(SetTerrainEditLayerAlpha(world, terrain, base, TerrainToolTargetType::Heightmap,
                                     OpsHalfAlpha),
            "Cannot change the alpha of a locked edit layer (terrain ");
    // 잠긴 spline도 alpha 미지원 글이다(지원 검사가 잠금보다 먼저 — UE CanSetLayerAlpha).
    refused(SetTerrainEditLayerAlpha(world, terrain, splines, TerrainToolTargetType::Heightmap,
                                     OpsHalfAlpha),
            "Cannot change alpha : the type of layer Splines (");
    CHECK(scene.logs.LastToolWarning().Contains(StringView("doesn't support alpha (terrain "),
                                                StringComparison::CaseSensitive));
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Visibility,
                                     OpsHalfAlpha),
            "Cannot change alpha : the type of layer Upper (");
    refused(RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("upper")),
            "This edit layer name already exists (terrain ");
    refused(RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("Base")),
            "This edit layer name already exists (terrain ");

    // 입력 오류: 같은 자리·범위 밖 자리, 범위 밖·유한하지 않은 alpha, null 칠 layer.
    refused(ReorderTerrainEditLayer(world, terrain, upper, OpsUpper), nullptr);
    refused(ReorderTerrainEditLayer(world, terrain, upper, OpsLayerCount), nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     OpsOutsideAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     OpsBelowHeightAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     platform::PlatformMath::QuietNaN<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     platform::PlatformMath::Infinity<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                     -platform::PlatformMath::Infinity<float>()),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap,
                                     OpsNegativeWeightAlpha),
            nullptr);
    refused(SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap,
                                     OpsOutsideAlpha),
            nullptr);
    refused(SetTerrainEditLayerSubtractive(world, terrain, upper, AssetId{}, true), nullptr);

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    const Name baseName = scene.fixture.Intern("Base");
    const Name upperName = scene.fixture.Intern("Upper");
    scene.ReadLayer(OpsBase, [&](TerrainEditLayer& layer) noexcept {
        CHECK(layer.visible);
        CHECK(layer.heightAlpha == 1.0f);
        CHECK(layer.name == baseName);
    });
    scene.ReadLayer(OpsUpper, [&](TerrainEditLayer& layer) noexcept {
        CHECK(layer.heightAlpha == 1.0f);
        CHECK(layer.weightAlpha == 1.0f);
        CHECK(layer.subtractiveLayers.IsEmpty());
        CHECK(layer.name == upperName);
    });
    CHECK(!scene.HasMerge());

    // 없는 GUID는 NotFound, 주인이 아닌 handle은 읽기 오류다(로그 없음 — 입력 조회).
    auto missing = SetTerrainEditLayerVisible(world, terrain, OpsMissingGuid(), false);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    auto missingOnly = ShowOnlyTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missingOnly);
    CHECK(missingOnly.Error() == ErrorCode::NotFound);
    auto notOwner = SetTerrainEditLayerVisible(world, scene.component, upper, false);
    REQUIRE(!notOwner);
    CHECK(notOwner.Error() == ErrorCode::TypeMismatch);
    CHECK(scene.logs.ToolWarnings() == warnings);
    CHECK(scene.logs.ToolErrors() == errors);
}

// 거부가 없는 조작은 잠긴 layer에도 된다: 잠금 풀기, 빼기 표지(UE 체크 칸도 잠금을 보지 않는다),
// None 이름 질의. Reorder는 내려놓는 자리를 보지 않는다(잠긴 layer 자리로 옮길 수 있다).
TEST(Terrain_EditLayerOpsLockedPositive) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    scene.SetLocked(OpsUpper, true);

    auto subtractive = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true);
    REQUIRE(subtractive);
    CHECK(subtractive.Value());
    CHECK(scene.TakeFullMerge());
    CHECK(OpsRefusal([&] { return CanRenameTerrainEditLayer(world, terrain, base, Name{}); }) ==
          TerrainEditLayerRefusal::None);

    auto moved = ReorderTerrainEditLayer(world, terrain, base, OpsUpper);
    REQUIRE(moved);
    CHECK(moved.Value());
    CHECK(scene.TakeFullMerge());
    const Guid baseLast[OpsLayerCount] = {OpsLayerGuid(OpsSplines), upper, base};
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, baseLast));

    auto unlocked = SetTerrainEditLayerLocked(world, terrain, upper, false);
    REQUIRE(unlocked);
    CHECK(unlocked.Value());
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        CHECK(!layer.locked);
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
    });
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 진행 중 InteractiveEdit가 있으면 조작은 아무것도 바꾸기 전에 Busy다. 같은 값이라 쓰지 않을
// 조작(이미 그 상태인 빼기 표지)도 편집 진입을 본다.
TEST(Terrain_EditLayerOpsBusyDuringInteractiveEdit) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, OpsLayerGuid(OpsSplines), upper};
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});

    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    const auto busy = [](const Result<bool>& result) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::Busy);
    };
    busy(ReorderTerrainEditLayer(world, terrain, upper, 0));
    busy(RenameTerrainEditLayer(world, terrain, upper, scene.fixture.Intern("Hills")));
    busy(SetTerrainEditLayerVisible(world, terrain, base, false));
    busy(SetTerrainEditLayerVisible(world, terrain, base, true));
    busy(SetTerrainEditLayerLocked(world, terrain, base, true));
    busy(SetTerrainEditLayerAlpha(world, terrain, base, TerrainToolTargetType::Weightmap,
                                  OpsHalfAlpha));
    busy(SetTerrainEditLayerSubtractive(world, terrain, base, OpsRock, true));
    busy(SetTerrainEditLayerSubtractive(world, terrain, base, OpsRock, false));
    busy(ShowOnlyTerrainEditLayer(world, terrain, base));
    busy(ShowAllTerrainEditLayers(world, terrain));
    REQUIRE(edit.Value().Cancel());

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    scene.ReadLayer(OpsBase, [](TerrainEditLayer& layer) noexcept {
        CHECK(layer.visible);
        CHECK(!layer.locked);
        CHECK(layer.weightAlpha == 1.0f);
        CHECK(layer.subtractiveLayers.IsEmpty());
    });
    CHECK(!scene.HasMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// editLayers의 null 항목·파괴된 layer는 불변식 위반이라 질의와 조작 모두 Error 하나와 오류다.
TEST(Terrain_EditLayerOpsBrokenStack) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid base = OpsLayerGuid(OpsBase);

    // 파괴된 layer: 논리 접근이 바로 닫혀 읽을 수 없다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), scene.layers[OpsSplines]));
    auto destroyed = SetTerrainEditLayerVisible(world, terrain, base, false);
    REQUIRE(!destroyed);
    CHECK(destroyed.Error() != ErrorCode::NotFound);
    CHECK(scene.logs.ToolErrors() == 1);
    auto query = CanCollapseAllTerrainEditLayers(world, terrain);
    REQUIRE(!query);
    CHECK(scene.logs.ToolErrors() == 2);

    // 다른 형 항목은 참조 배열 형 검사가 막아 만들 수 없다(그래서 시험하지 않는다).
    CHECK(!world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        return world.Objects().SetReferenceAt(world.Access(), terrain, owner.editLayers, OpsSplines,
                                              scene.component);
    }));

    // null 항목: InvalidArgument.
    REQUIRE(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        return world.Objects().SetReferenceAt(world.Access(), terrain, owner.editLayers, OpsSplines,
                                              ObjectHandle{});
    }));
    auto empty = ShowAllTerrainEditLayers(world, terrain);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolErrors() == 3);
    scene.ReadLayer(OpsBase, [](TerrainEditLayer& layer) noexcept { CHECK(layer.visible); });
    CHECK(!scene.HasMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
}

// Reorder는 원소 쓰기로 순서만 바꾸고(편집 원천 그대로) 전체 병합을 예약한다. 참조 기록으로
// 되돌리고 다시 적용할 수 있다.
TEST(Terrain_EditLayerOpsReorder) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid initial[OpsLayerCount] = {base, splines, upper};
    const Guid upperFirst[OpsLayerCount] = {upper, base, splines};
    const Guid baseLast[OpsLayerCount] = {upper, splines, base};
    const Guid upperMiddle[OpsLayerCount] = {splines, upper, base};
    const Guid editLayersField = OpsEditLayersField();
    REQUIRE(editLayersField != Guid{});

    UndoReferenceValue record(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoReferences(world.Objects(), world.Access(), scene.owner, editLayersField,
                                  record));

    auto moved = ReorderTerrainEditLayer(world, scene.owner, upper, 0);
    REQUIRE(moved);
    CHECK(moved.Value());
    CHECK(scene.TakeFullMerge());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperFirst));

    // 편집 원천은 GUID로 이어 그대로다.
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        CHECK(value.EditData()->layers.Size() == OpsLayerCount);
        CHECK(value.EditData()->layers[0].layerGuid == base);
    }));

    // 묶음은 새 순서로 열린다.
    TerrainDiscardChangeSink sink;
    {
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().LayerCount() == OpsLayerCount);
        for (usize index = 0; index < OpsLayerCount; ++index) {
            CHECK(edit.Value().LayerAt(index).state.layerGuid == upperFirst[index]);
        }
    }

    // 참조 기록 undo는 이전 순서로, 같은 기록을 다시 적용하면 redo다.
    Guid fields[] = {editLayersField};
    UndoReferenceValue* references[] = {&record};
    const UndoTarget targets[] = {{.object = scene.owner,
                                   .referenceFields = Span<const Guid>(fields),
                                   .references = Span<UndoReferenceValue* const>(references)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    scene.Order(order);
    CHECK(OpsSameOrder(order, initial));
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperFirst));

    // 위쪽으로 옮기기도 한 칸씩 민다.
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, base, OpsUpper));
    scene.Order(order);
    CHECK(OpsSameOrder(order, baseLast));
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, upper, OpsSplines));
    scene.Order(order);
    CHECK(OpsSameOrder(order, upperMiddle));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Rename·보이기·잠그기·alpha·빼기 표지: 같은 값이면 쓰지 않고 예약도 없다. 결과에 영향을 주는
// 속성만 전체 병합을 예약한다.
TEST(Terrain_EditLayerOpsProperties) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Name hills = scene.fixture.Intern("Hills");

    auto renamed = RenameTerrainEditLayer(world, terrain, upper, hills);
    REQUIRE(renamed);
    CHECK(renamed.Value());
    CHECK(!scene.HasMerge());
    scene.ReadLayer(OpsUpper,
                    [&](TerrainEditLayer& layer) noexcept { CHECK(layer.name == hills); });
    // None 이름도 받는다(UE SetName).
    auto cleared = RenameTerrainEditLayer(world, terrain, upper, Name{});
    REQUIRE(cleared);
    CHECK(cleared.Value());

    auto hidden = SetTerrainEditLayerVisible(world, terrain, upper, false);
    REQUIRE(hidden);
    CHECK(hidden.Value());
    CHECK(scene.TakeFullMerge());
    auto hiddenAgain = SetTerrainEditLayerVisible(world, terrain, upper, false);
    REQUIRE(hiddenAgain);
    CHECK(!hiddenAgain.Value());
    CHECK(!scene.HasMerge());

    auto locked = SetTerrainEditLayerLocked(world, terrain, upper, true);
    REQUIRE(locked);
    CHECK(locked.Value());
    CHECK(!scene.HasMerge());
    auto unlocked = SetTerrainEditLayerLocked(world, terrain, upper, false);
    REQUIRE(unlocked);
    CHECK(unlocked.Value());

    // alpha 경계 −1·0·1은 받는다(높이), weight 0·1도 받는다.
    const float heightAlphas[] = {-1.0f, 0.0f, 1.0f};
    for (const float alpha : heightAlphas) {
        auto set = SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap,
                                            alpha);
        REQUIRE(set);
        CHECK(set.Value());
        CHECK(scene.TakeFullMerge());
        scene.ReadLayer(
            OpsUpper, [&](TerrainEditLayer& layer) noexcept { CHECK(layer.heightAlpha == alpha); });
    }

    auto sameAlpha =
        SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Heightmap, 1.0f);
    REQUIRE(sameAlpha);
    CHECK(!sameAlpha.Value());
    auto weight =
        SetTerrainEditLayerAlpha(world, terrain, upper, TerrainToolTargetType::Weightmap, 0.0f);
    REQUIRE(weight);
    CHECK(weight.Value());
    CHECK(scene.TakeFullMerge());
    scene.ReadLayer(OpsUpper,
                    [](TerrainEditLayer& layer) noexcept { CHECK(layer.weightAlpha == 0.0f); });

    // 빼기 표지는 asset id 정렬 자리에 넣고 뺀다. 이미 그 상태면 바뀌지 않는다.
    const AssetId inserts[] = {OpsSand, OpsRock, OpsGrass};
    for (const AssetId& paint : inserts) {
        auto set = SetTerrainEditLayerSubtractive(world, terrain, upper, paint, true);
        REQUIRE(set);
        CHECK(set.Value());
        CHECK(scene.TakeFullMerge());
    }

    auto again = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true);
    REQUIRE(again);
    CHECK(!again.Value());
    auto removed = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsGrass, false);
    REQUIRE(removed);
    CHECK(removed.Value());
    auto absent = SetTerrainEditLayerSubtractive(world, terrain, upper, OpsGrass, false);
    REQUIRE(absent);
    CHECK(!absent.Value());
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        REQUIRE(layer.subtractiveLayers.Size() == 2);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
        CHECK(layer.subtractiveLayers[1].asset == OpsSand);
        CHECK(layer.Validate());
    });
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Show Only·Show All은 잠긴 layer도 바꾸고(UE) 바뀌는 layer만 쓴다.
TEST(Terrain_EditLayerOpsShowOnlyAndAll) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    scene.SetLocked(OpsUpper, true);
    scene.SetLocked(OpsSplines, true);

    auto only = ShowOnlyTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase));
    REQUIRE(only);
    CHECK(only.Value());
    CHECK(scene.TakeFullMerge());
    for (usize index = 0; index < OpsLayerCount; ++index) {
        scene.ReadLayer(index, [&](TerrainEditLayer& layer) noexcept {
            CHECK(layer.visible == (index == OpsBase));
        });
    }

    auto onlyAgain = ShowOnlyTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsBase));
    REQUIRE(onlyAgain);
    CHECK(!onlyAgain.Value());
    CHECK(!scene.HasMerge());

    auto all = ShowAllTerrainEditLayers(world, scene.owner);
    REQUIRE(all);
    CHECK(all.Value());
    CHECK(scene.TakeFullMerge());
    for (usize index = 0; index < OpsLayerCount; ++index) {
        scene.ReadLayer(index, [](TerrainEditLayer& layer) noexcept { CHECK(layer.visible); });
    }

    auto allAgain = ShowAllTerrainEditLayers(world, scene.owner);
    REQUIRE(allAgain);
    CHECK(!allAgain.Value());

    // 잠긴 layer만 숨기기를 조작 함수로 하면 거부한다(메뉴 규칙) — Show Only와 다르다.
    auto hide = SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false);
    REQUIRE(!hide);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 보이기를 바꾼 뒤 예약을 처리한 병합 결과는 같은 layer 상태의 직접 병합과 같다. spline layer는
// height alpha 평면이 없다(처리도 alpha 0 평면으로 읽는다 — 묶음 읽기와 같은 규칙).
TEST(Terrain_EditLayerOpsMergeMatchesDirect) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsNoPaintLayers paintLayers;
    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    const auto mergedMatchesDirect = [&](Array<uint16>& merged, const Guid& top) noexcept {
        REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, world.Access()));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        Array<uint16> direct(TerrainAllocator());
        REQUIRE(merged.TryResize(OpsVertices));
        REQUIRE(direct.TryResize(OpsVertices));
        REQUIRE(edit.Value().Data().ReadMergedHeights(whole, merged.View()));
        REQUIRE(edit.Value().Data().ReadCombinedHeights(top, whole, direct.View()));
        CHECK(OpsSameHeights(merged, direct));
    };

    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    Array<uint16> shown(TerrainAllocator());
    mergedMatchesDirect(shown, OpsLayerGuid(OpsUpper));

    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), false));
    CHECK(scene.HasMerge());
    Array<uint16> hidden(TerrainAllocator());
    mergedMatchesDirect(hidden, OpsLayerGuid(OpsUpper));
    CHECK(!scene.HasMerge());
    REQUIRE(hidden.Size() == OpsVertices);
    CHECK(!OpsSameHeights(shown, hidden));
    CHECK(hidden[0] == OpsBaseHeight);

    // Reorder 뒤(spline layer가 맨 위 — alpha 0 평면)도 처리 결과가 직접 병합과 같다.
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, OpsLayerGuid(OpsUpper), true));
    REQUIRE(ReorderTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), 0));
    CHECK(scene.HasMerge());
    Array<uint16> reordered(TerrainAllocator());
    mergedMatchesDirect(reordered, OpsLayerGuid(OpsSplines));
    CHECK(!scene.HasMerge());
    CHECK(OpsSameHeights(shown, reordered));

    // Clear(높이) 뒤도 처리 결과가 직접 병합과 같다(Upper 높이가 빠진다).
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                  TerrainEditLayerClearTargets::Heightmap, discard));
    CHECK(scene.HasMerge());
    Array<uint16> cleared(TerrainAllocator());
    mergedMatchesDirect(cleared, OpsLayerGuid(OpsSplines));
    REQUIRE(cleared.Size() == OpsVertices);
    CHECK(cleared[0] == OpsBaseHeight);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Clear 질의는 UE CanEditLayer 순서(숨김, 잠김, spline 전용, 편집 도구 미지원)이고, 칠 layer
// 하나는 그 뒤 layer info를 본다. 로그가 없다.
TEST(Terrain_EditLayerOpsClearQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const auto clear = [&](const Guid& layer) noexcept {
        return OpsRefusal([&] { return CanClearTerrainEditLayer(world, terrain, layer); });
    };
    const auto clearPaint = [&](const Guid& layer, const AssetId& paint) noexcept {
        return OpsRefusal(
            [&] { return CanClearTerrainEditLayerPaintLayer(world, terrain, layer, paint); });
    };

    CHECK(clear(upper) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, OpsGrass) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, EngineTerrainHoleLayerId) == TerrainEditLayerRefusal::None);
    CHECK(clearPaint(upper, AssetId{}) == TerrainEditLayerRefusal::NoLayerInfo);
    CHECK(clear(splines) == TerrainEditLayerRefusal::ReservedForSplines);
    // layer 쪽 거부가 layer info보다 먼저다.
    CHECK(clearPaint(splines, AssetId{}) == TerrainEditLayerRefusal::ReservedForSplines);

    scene.SetLocked(OpsUpper, true);
    CHECK(clear(upper) == TerrainEditLayerRefusal::Locked);
    // 숨김이 잠금보다 먼저다.
    scene.ChangeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    CHECK(clear(upper) == TerrainEditLayerRefusal::Hidden);
    CHECK(clearPaint(upper, OpsGrass) == TerrainEditLayerRefusal::Hidden);
    scene.SetLocked(OpsSplines, true);
    CHECK(clear(splines) == TerrainEditLayerRefusal::Locked);

    auto missing = CanClearTerrainEditLayer(world, terrain, OpsMissingGuid());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Clear 거부는 Warning 하나(UE 이유 글)와 InvalidArgument, 빈·모르는 대상 표지는 Error다. 아무것도
// 바꾸지 않고 기록·예약도 없다.
TEST(Terrain_EditLayerOpsClearRefusals) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before = scene.Entry(scene.component, OpsUpper);
    OpsRecordingSink sink;
    uint32 warnings = 0;
    uint32 errors = 0;
    const auto refused = [&](const Result<bool>& result, const char* reason) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        const bool warning = reason != nullptr;
        warnings += warning ? 1 : 0;
        errors += warning ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (warning) {
            CHECK(OpsWarned(scene.logs, reason));
        }
    };

    refused(ClearTerrainEditLayer(world, terrain, splines, TerrainEditLayerClearTargets::Heightmap,
                                  sink),
            "This layer is reserved for terrain splines. (terrain ");
    refused(ClearTerrainEditLayerPaintLayer(world, terrain, upper, AssetId{}, sink),
            "This layer has no layer info assigned yet. You must create or assign a layer info "
            "before you can paint this layer. (terrain ");
    refused(ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::None, sink),
            nullptr);
    refused(ClearTerrainEditLayer(world, terrain, upper,
                                  static_cast<TerrainEditLayerClearTargets>(OpsUnknownClearTarget),
                                  sink),
            nullptr);

    scene.SetLocked(OpsUpper, true);
    refused(
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Weightmap, sink),
        "This layer is locked. You must unlock it before you can work on this layer. (terrain ");
    scene.ChangeLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    refused(ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsGrass, sink),
            "Painting or sculpting in a hidden layer is not allowed. (terrain ");

    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before));
    CHECK(sink.entries.IsEmpty());
    CHECK(!scene.HasMerge());
}

// 대상 표지마다 지운 항목: 칠 layer 하나는 그 평면만(alpha 평면 포함, 구멍 layer도), Weightmap은
// 구멍 아닌 평면, Heightmap은 높이만 32768, Visibility는 구멍 평면만. 높이·height alpha·남은 평면은
// byte 그대로고, 주인·region component 모두 바뀌며 다른 layer와 빼기 표지는 그대로다. 이미
// 지워졌으면 변화·기록·예약이 없다.
TEST(Terrain_EditLayerOpsClearTargets) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle terrain = scene.owner;
    const Guid upper = OpsLayerGuid(OpsUpper);
    const ObjectHandle components[OpsClearComponents] = {scene.component, scene.regionComponent};
    for (const ObjectHandle target : components) {
        OpsSetHeightAlpha(world, target, OpsUpper, OpsUpperHeightAlpha);
    }

    const TerrainEditLayerData baseBefore[OpsClearComponents] = {
        scene.Entry(scene.component, OpsBase), scene.Entry(scene.regionComponent, OpsBase)};
    TerrainEditLayerData expected[OpsClearComponents] = {
        scene.Entry(scene.component, OpsUpper), scene.Entry(scene.regionComponent, OpsUpper)};
    const auto matches = [&]() noexcept {
        for (usize index = 0; index < OpsClearComponents; ++index) {
            CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), expected[index]));
        }
    };

    REQUIRE(SetTerrainEditLayerSubtractive(world, terrain, upper, OpsRock, true));
    CHECK(scene.TakeFullMerge());

    // 칠 layer 하나(alpha 평면이 있는 rock): 그 평면만 빼고 weight 병합만 예약한다. 없는 평면이면
    // 변화 없음.
    OpsRecordingSink sink;
    auto rock = ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsRock, sink);
    REQUIRE(rock);
    CHECK(rock.Value());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Weightmap);
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, OpsRock);
    }

    matches();
    auto absent = ClearTerrainEditLayerPaintLayer(world, terrain, upper, OpsSand, sink);
    REQUIRE(absent);
    CHECK(!absent.Value());
    CHECK(!scene.HasMerge());

    // Weightmap: 구멍이 아닌 평면(grass)을 뺀다. 높이·height alpha·구멍 평면은 그대로다.
    auto weights =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Weightmap, sink);
    REQUIRE(weights);
    CHECK(weights.Value());
    CHECK(scene.TakeFullMerge());
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, OpsGrass);
        CHECK(OpsHasWeights(entry, EngineTerrainHoleLayerId));
        CHECK(OpsAllHeights(entry, OpsUpperHeight));
    }

    matches();

    // Heightmap: 높이만 32768이다.
    const usize recorded = sink.entries.Size();
    auto heights =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(heights);
    CHECK(heights.Value());
    CHECK(scene.TakeMergeKinds() == (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithHeights(entry, TerrainHeightCodec::DefaultHeight);
    }

    matches();

    // 기록: component마다 Removed(원래)·Added(지운 항목), 같은 자리, 칸 순서(주인 (0, 0) 먼저).
    const usize pairs = OpsClearComponents * OpsRecordsPerComponent;
    REQUIRE(sink.entries.Size() == recorded + pairs);
    for (usize index = 0; index < pairs; ++index) {
        const OpsRecordedEntry& entry = sink.entries[recorded + index];
        const usize component = index / OpsRecordsPerComponent;
        CHECK(entry.component == components[component]);
        CHECK(entry.layerGuid == upper);
        CHECK(entry.position == OpsUpper);
        REQUIRE(entry.hasData);
        if (index % OpsRecordsPerComponent == 0) {
            CHECK(entry.change == TerrainLayerEntryChange::Removed);
            CHECK(OpsAllHeights(entry.data, OpsUpperHeight));
        } else {
            CHECK(entry.change == TerrainLayerEntryChange::Added);
            CHECK(OpsSameEntry(entry.data, expected[component]));
        }
    }

    CHECK(sink.rectChanges == 0);
    auto again =
        ClearTerrainEditLayer(world, terrain, upper, TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(again);
    CHECK(!again.Value());
    CHECK(sink.entries.Size() == recorded + pairs);
    CHECK(!scene.HasMerge());

    // 칠 layer 하나로 구멍 layer를 뺀다(UE ClearPaintLayer는 visibility layer도 받는다). 그 뒤
    // Visibility는 변화 없음이다.
    auto hole =
        ClearTerrainEditLayerPaintLayer(world, terrain, upper, EngineTerrainHoleLayerId, sink);
    REQUIRE(hole);
    CHECK(hole.Value());
    CHECK(scene.TakeMergeKinds() == TerrainMergeKind::Weightmap);
    for (TerrainEditLayerData& entry : expected) {
        entry = OpsWithoutWeights(entry, EngineTerrainHoleLayerId);
        CHECK(entry.weights.IsEmpty());
        CHECK(entry.heightAlpha.Size() == OpsVertices);
    }

    matches();
    auto visibility = ClearTerrainEditLayer(world, terrain, upper,
                                            TerrainEditLayerClearTargets::Visibility, sink);
    REQUIRE(visibility);
    CHECK(!visibility.Value());
    CHECK(!scene.HasMerge());

    // 다른 layer(Base)는 주인·region 모두 byte 그대로다.
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsBase), baseBefore[index]));
    }

    // layer 객체의 빼기 표지는 그대로다(UE WeightmapLayerAllocationBlend도 남는다).
    scene.ReadLayer(OpsUpper, [](TerrainEditLayer& layer) noexcept {
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
    });
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 바꿔 넣기 기록을 멱등 규칙으로 되돌리면 원래 항목, 다시 적용하면 지운 항목이다(두 대상 한 번에).
TEST(Terrain_EditLayerOpsClearUndoRedo) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle components[OpsClearComponents] = {scene.component, scene.regionComponent};
    const TerrainEditLayerData before[OpsClearComponents] = {
        scene.Entry(scene.component, OpsUpper), scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink sink;
    REQUIRE(ClearTerrainEditLayer(
        world, scene.owner, OpsLayerGuid(OpsUpper),
        TerrainEditLayerClearTargets::Heightmap | TerrainEditLayerClearTargets::Visibility, sink));
    const TerrainEditLayerData after[] = {scene.Entry(scene.component, OpsUpper),
                                          scene.Entry(scene.regionComponent, OpsUpper)};
    for (const TerrainEditLayerData& entry : after) {
        CHECK(OpsAllHeights(entry, TerrainHeightCodec::DefaultHeight));
        CHECK(!OpsHasWeights(entry, EngineTerrainHoleLayerId));
        CHECK(OpsHasWeights(entry, OpsGrass));
    }

    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), before[index]));
    }

    OpsApplyEntries(world, sink, false);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), after[index]));
    }

    // 자리도 그대로다(Upper는 맨 위).
    CHECK(world.With<TerrainComponent>(scene.regionComponent, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        auto position = value.EditData()->FindLayerIndex(OpsLayerGuid(OpsUpper));
        REQUIRE(position);
        CHECK(position.Value() == OpsUpper);
    }));
}

// 두 번째 component의 기록이 실패하면 그 오류이고 아무 component도 바뀌지 않는다(Error 하나, 예약
// 없음). 예산을 넘는 기록은 Warning이다.
TEST(Terrain_EditLayerOpsClearSinkFailureAndBudget) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink failing;
    failing.failAt = 2;
    auto failed = ClearTerrainEditLayer(world, scene.owner, upper,
                                        TerrainEditLayerClearTargets::Heightmap, failing);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::Cancelled);
    // 주인 component의 한 쌍만 기록됐다.
    CHECK(failing.entries.Size() == OpsRecordsPerComponent);
    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before[0]));
    CHECK(OpsSameEntry(scene.Entry(scene.regionComponent, OpsUpper), before[1]));
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(!scene.HasMerge());

    OpsRecordingSink small;
    small.budget = 1;
    auto cleared = ClearTerrainEditLayer(world, scene.owner, upper,
                                         TerrainEditLayerClearTargets::Heightmap, small);
    REQUIRE(cleared);
    CHECK(cleared.Value());
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("more than the undo budget of 1 bytes"),
                                                StringComparison::CaseSensitive));
    CHECK(scene.logs.ToolErrors() == 1);
}

// 진행 중 InteractiveEdit가 있으면 Clear는 Busy이고 아무것도 기록하지 않는다. 이미 지운 대상(변화
// 없는 길)도 Busy다(개정 45).
TEST(Terrain_EditLayerOpsClearBusy) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                  TerrainEditLayerClearTargets::Heightmap, discard));
    CHECK(scene.TakeFullMerge());
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    OpsRecordingSink sink;
    auto busy = ClearTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper),
                                      TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(!busy);
    CHECK(busy.Error() == ErrorCode::Busy);
    auto busyPaint =
        ClearTerrainEditLayerPaintLayer(world, scene.owner, OpsLayerGuid(OpsUpper), OpsGrass, sink);
    REQUIRE(!busyPaint);
    CHECK(busyPaint.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());
    CHECK(sink.entries.IsEmpty());
    CHECK(!scene.HasMerge());
    const TerrainEditLayerData upper = scene.Entry(scene.component, OpsUpper);
    CHECK(OpsAllHeights(upper, TerrainHeightCodec::DefaultHeight));
    CHECK(OpsHasWeights(upper, OpsGrass));
}

// Weightmap·Visibility Clear 뒤 처리한 병합 weight는 남은 layer만의 값이다(처리 결과 = 직접
// 병합 — weight 쪽: Base grass만 남고 Upper의 rock·구멍은 빠진다).
TEST(Terrain_EditLayerOpsClearWeightsMerge) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    const Guid upper = OpsLayerGuid(OpsUpper);
    TerrainDiscardChangeSink discard;
    REQUIRE(ClearTerrainEditLayer(world, scene.owner, upper,
                                  TerrainEditLayerClearTargets::Weightmap, discard));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, world.Access()));
    CHECK(!scene.HasMerge());
    CHECK(OpsMergedWeight(world, OpsGrass) == OpsGrassWeight);
    CHECK(OpsMergedWeight(world, OpsRock) == 0);
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == OpsHoleWeight);

    REQUIRE(ClearTerrainEditLayer(world, scene.owner, upper,
                                  TerrainEditLayerClearTargets::Visibility, discard));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, world.Access()));
    CHECK(OpsMergedWeight(world, OpsGrass) == OpsGrassWeight);
    CHECK(OpsMergedWeight(world, EngineTerrainHoleLayerId) == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Create 질의는 상한(MaxLayersReached)을 먼저, 그다음 하나만 둘 수 있는
// 종류(SingleLayerKindExists)를 보고 로그를 남기지 않는다. 종류 입력 오류(추상 형·edit layer가 아닌
// 형·등록되지 않은 id)는 로그 없이 InvalidArgument다.
TEST(Terrain_EditLayerOpsCreateQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const TypeId splines = ObjectTypeIdOf<TerrainSplineLayer>();
    const auto query = [&](TypeId kind) noexcept {
        return OpsRefusal(
            [&] { return CanCreateTerrainEditLayer(world, scene.owner, kind, settings); });
    };

    CHECK(query(standard) == TerrainEditLayerRefusal::None);
    CHECK(query(splines) == TerrainEditLayerRefusal::SingleLayerKindExists);
    settings.maxNumberOfLayers = static_cast<int32>(OpsLayerCount);
    CHECK(query(standard) == TerrainEditLayerRefusal::MaxLayersReached);
    CHECK(query(splines) == TerrainEditLayerRefusal::MaxLayersReached);

    const TypeId wrong[] = {GeneratedType<TerrainEditLayer>::Id(),
                            GeneratedType<TerrainComponent>::Id(), OpsMissingGuid()};
    for (const TypeId kind : wrong) {
        auto refusal = CanCreateTerrainEditLayer(world, scene.owner, kind, settings);
        REQUIRE(!refusal);
        CHECK(refusal.Error() == ErrorCode::InvalidArgument);
    }

    // spline layer가 없으면 spline도 만들 수 있다.
    OpsScene single(1);
    REQUIRE(single.ready);
    TerrainSettings defaults(TerrainAllocator());
    CHECK(OpsRefusal([&] {
              return CanCreateTerrainEditLayer(single.GetWorld(), single.owner, splines, defaults);
          }) == TerrainEditLayerRefusal::None);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(single.logs.ToolWarnings() == 0);
    CHECK(single.logs.ToolErrors() == 0);
}

// Create 거부는 InvalidArgument와 UE 이유 글 Warning 하나, 종류 입력 오류는 Error 하나이고 아무것도
// 바꾸지 않는다(객체·항목·기록·예약 없음). 같은 종류가 둘이면 복수 글이다.
TEST(Terrain_EditLayerOpsCreateRefusals) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    OpsRecordingSink sink;
    uint32 warnings = 0;
    uint32 errors = 0;
    const auto refused = [&](const Result<Guid>& result, const char* prefix,
                             const char* contains) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        warnings += prefix != nullptr ? 1 : 0;
        errors += prefix != nullptr ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (prefix != nullptr) {
            CHECK(OpsWarned(scene.logs, prefix));
            CHECK(scene.logs.LastToolWarning().Contains(StringView(contains),
                                                        StringComparison::CaseSensitive));
        }

        CHECK(sink.entries.IsEmpty());
        CHECK(sink.creates == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    };

    refused(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainSplineLayer>(), Name{},
                                   settings, sink),
            "Cannot create layer of type TerrainSplineLayer : ",
            " : 1 layer of this type already exists and only 1 is allowed (terrain ");
    settings.maxNumberOfLayers = static_cast<int32>(OpsLayerCount);
    refused(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                   Name{}, settings, sink),
            "Currently disabled as the max number of layers has been reached.",
            "terrain settings : maxNumberOfLayers (terrain ");
    refused(CreateTerrainEditLayer(world, scene.owner, GeneratedType<TerrainEditLayer>::Id(),
                                   Name{}, settings, sink),
            nullptr, nullptr);
    refused(CreateTerrainEditLayer(world, scene.owner, GeneratedType<TerrainComponent>::Id(),
                                   Name{}, settings, sink),
            nullptr, nullptr);
    refused(CreateTerrainEditLayer(world, scene.owner, OpsMissingGuid(), Name{}, settings, sink),
            nullptr, nullptr);

    // 주인이 아닌 handle은 읽기 오류다(로그 없음).
    auto notOwner = CreateTerrainEditLayer(
        world, scene.component, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(!notOwner);
    CHECK(notOwner.Error() == ErrorCode::TypeMismatch);
    CHECK(scene.logs.ToolErrors() == errors);

    // 같은 종류의 layer가 둘이면 복수 글이다(목록만 본다 — 편집 원천은 열지 않는다).
    auto extra = world.Objects().NewObject<TerrainSplineLayer>(
        world.Access(), ObjectTypeIdOf<TerrainSplineLayer>(), scene.owner, "MoreSplines");
    REQUIRE(extra);
    const ObjectHandle second = extra.Value().Handle();
    REQUIRE(world.With<TerrainEditLayer>(
        second, [](TerrainEditLayer& layer) noexcept { layer.guid = OpsMissingGuid(); }));
    REQUIRE(world.With<Terrain>(scene.owner, [&](Terrain& terrain) noexcept {
        return world.Objects().AddReference(world.Access(), scene.owner, terrain.editLayers,
                                            second);
    }));
    TerrainSettings defaults(TerrainAllocator());
    auto plural = CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainSplineLayer>(),
                                         Name{}, defaults, sink);
    REQUIRE(!plural);
    CHECK(plural.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == warnings + 1);
    CHECK(scene.logs.LastToolWarning().Contains(
        StringView(" : 2 layers of this type already exist and only 1 is allowed (terrain "),
        StringComparison::CaseSensitive));
    CHECK(sink.creates == 0);
}

// Create는 맨 위에 layer를 붙이고 주인·region component 모두에 중립 항목을 넣는다. 이름은 UE
// GenerateUniqueLayerName(None이면 "Layer1", 같은 이름이 없는 요청 이름은 그대로, 대소문자만 다른
// 이름은 번호, 번호 붙은 이름 "Layer_3"은 글 뒤에 번호 "Layer_31"), 객체 이름은 `<형
// 조각>_<n>`이다. component마다 Added(자리 = 끝, added null)를 기록하고 병합은 예약하지 않는다.
// 기록을 되돌리면 항목이 빠지고 다시 적용하면 중립 항목이 들어간다.
TEST(Terrain_EditLayerOpsCreate) {
    OpsScene scene(OpsLayerCount, false, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    OpsRecordingSink sink;

    struct Expected {
        Name requested;
        const char* layerName;
        const char* objectName;
    };

    const Expected expected[OpsCreateSteps] = {
        {Name{}, "Layer1", "TerrainStandardLayer_0"},
        {scene.fixture.Intern("Layer"), "Layer", "TerrainStandardLayer_1"},
        {scene.fixture.Intern("layer"), "layer2", "TerrainStandardLayer_2"},
        {scene.fixture.Intern("Layer_3"), "Layer_3", "TerrainStandardLayer_3"},
        {scene.fixture.Intern("Layer_3"), "Layer_31", "TerrainStandardLayer_4"},
    };
    Guid created[OpsCreateSteps] = {};
    usize layerCount = OpsLayerCount;
    for (usize step = 0; step < OpsCreateSteps; ++step) {
        const usize recorded = sink.entries.Size();
        auto made = CreateTerrainEditLayer(world, scene.owner, standard, expected[step].requested,
                                           settings, sink);
        REQUIRE(made);
        created[step] = made.Value();
        CHECK(created[step] != Guid{});

        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(order.Size() == layerCount + 1);
        CHECK(order[layerCount] == created[step]);
        const ObjectHandle layer = OpsFindLayer(world, scene.owner, created[step]);
        CHECK(OpsLayerNameText(world, layer, expected[step].layerName));
        CHECK(OpsObjectNamed(world, layer, expected[step].objectName));
        CHECK(OpsIsInner(world, scene.owner, layer));
        CHECK(world.With<TerrainEditLayer>(layer, [](TerrainEditLayer& value) noexcept {
            CHECK(value.visible);
            CHECK(!value.locked);
            CHECK(value.subtractiveLayers.IsEmpty());
        }));

        REQUIRE(sink.entries.Size() ==
                recorded + OpsClearComponents * OpsCreateRecordsPerComponent);
        for (usize index = 0; index < OpsClearComponents; ++index) {
            const OpsRecordedEntry& entry = sink.entries[recorded + index];
            CHECK(entry.component == components[index]);
            CHECK(entry.layerGuid == created[step]);
            CHECK(entry.change == TerrainLayerEntryChange::Added);
            CHECK(entry.position == layerCount);
            CHECK(!entry.hasData);

            const OpsFoundEntry found = OpsEntryOf(world, components[index], created[step]);
            REQUIRE(found.found);
            CHECK(found.position == layerCount);
            CHECK(OpsIsNeutral(found.data));
        }

        ++layerCount;
    }

    // "Layer1"은 대소문자 무시로 "layer1"과 같아 "layer"는 "layer2"다(Name 비교 — "Layer2"와 같다).
    const Name caseOnly = scene.fixture.Intern("Layer2");
    CHECK(world.With<TerrainEditLayer>(
        OpsFindLayer(world, scene.owner, created[OpsCaseOnlyStep]),
        [&](TerrainEditLayer& value) noexcept { CHECK(value.name == caseOnly); }));
    CHECK(sink.creates == OpsCreateSteps);
    CHECK(sink.destroys == 0);
    CHECK(sink.rectChanges == 0);
    CHECK(!scene.HasMerge());

    // 기록 되돌리기·다시 적용(목록·객체는 에디터 sink 몫 — TN2d4).
    OpsApplyEntries(world, sink, true);
    for (const ObjectHandle component : components) {
        CHECK(OpsEntryCount(world, component) == OpsLayerCount);
    }

    OpsApplyEntries(world, sink, false);
    for (const ObjectHandle component : components) {
        CHECK(OpsEntryCount(world, component) == layerCount);
        for (const Guid& guid : created) {
            const OpsFoundEntry found = OpsEntryOf(world, component, guid);
            REQUIRE(found.found);
            CHECK(OpsIsNeutral(found.data));
        }
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// spline layer는 메뉴 이름 "Splines"로 만들고(같은 이름이 없으면 그대로), 만든 뒤에는 하나만 둘 수
// 있어 다시 만들기가 거부된다.
TEST(Terrain_EditLayerOpsCreateSplines) {
    OpsScene scene(1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId splines = ObjectTypeIdOf<TerrainSplineLayer>();
    TerrainDiscardChangeSink sink;
    auto made = CreateTerrainEditLayer(world, scene.owner, splines, scene.fixture.Intern("Splines"),
                                       settings, sink);
    REQUIRE(made);
    const ObjectHandle layer = OpsFindLayer(world, scene.owner, made.Value());
    CHECK(OpsLayerNameText(world, layer, "Splines"));
    CHECK(OpsObjectNamed(world, layer, "TerrainSplineLayer_0"));
    auto type = world.Objects().AcquireType(world.Access(), layer);
    REQUIRE(type);
    CHECK(type.Value().IsA(splines));
    CHECK(OpsRefusal([&] {
              return CanCreateTerrainEditLayer(world, scene.owner, splines, settings);
          }) == TerrainEditLayerRefusal::SingleLayerKindExists);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Delete는 component마다 항목 전체를 Removed로 기록한 뒤 목록·항목에서 빼고 객체를 없애며(이름이
// 풀리고 CollectInners에서 빠진다) 전체 병합을 예약한다. 기록을 되돌리면 같은 자리에 byte까지 같은
// 항목이 돌아온다. 거부는 LastLayer·Locked 글이고, 예산을 넘으면 Warning이다.
TEST(Terrain_EditLayerOpsDelete) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink sink;
    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, upper, sink));
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == OpsLayerCount - 1);
    CHECK(order[OpsBase] == base);
    CHECK(order[OpsSplines] == splines);
    REQUIRE(sink.entries.Size() == OpsClearComponents);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsRecordedEntry& entry = sink.entries[index];
        CHECK(entry.component == components[index]);
        CHECK(entry.layerGuid == upper);
        CHECK(entry.change == TerrainLayerEntryChange::Removed);
        CHECK(entry.position == OpsUpper);
        REQUIRE(entry.hasData);
        CHECK(OpsSameEntry(entry.data, before[index]));
        CHECK(!OpsEntryOf(world, components[index], upper).found);
    }

    CHECK(sink.destroys == 1);
    CHECK(!world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(!OpsNameTaken(world, scene.owner, OpsLayerNames[OpsUpper]));
    CHECK(!OpsIsInner(world, scene.owner, scene.layers[OpsUpper]));
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);

    // 기록 되돌리기는 같은 자리에 같은 항목을 넣고, 다시 적용하면 뺀다.
    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsFoundEntry found = OpsEntryOf(world, components[index], upper);
        REQUIRE(found.found);
        CHECK(found.position == OpsUpper);
        CHECK(OpsSameEntry(found.data, before[index]));
    }

    OpsApplyEntries(world, sink, false);
    for (const ObjectHandle component : components) {
        CHECK(!OpsEntryOf(world, component, upper).found);
    }

    // 잠긴 layer는 거부한다.
    scene.SetLocked(OpsSplines, true);
    OpsRecordingSink refusedSink;
    auto locked = DeleteTerrainEditLayer(world, scene.owner, splines, refusedSink);
    REQUIRE(!locked);
    CHECK(locked.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(OpsWarned(scene.logs, "Cannot delete a locked edit layer (terrain "));
    scene.SetLocked(OpsSplines, false);

    // 예산을 넘는 기록은 기록이 모두 성공한 뒤 Warning이고 지우기는 한다.
    OpsRecordingSink small;
    small.budget = 1;
    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, base, small));
    scene.Order(order);
    REQUIRE(order.Size() == 1);
    CHECK(order[0] == splines);
    REQUIRE(small.entries.Size() == OpsClearComponents);
    for (const OpsRecordedEntry& entry : small.entries) {
        CHECK(entry.layerGuid == base);
        CHECK(entry.change == TerrainLayerEntryChange::Removed);
        CHECK(entry.position == OpsBase);
    }

    for (const ObjectHandle component : components) {
        const OpsFoundEntry found = OpsEntryOf(world, component, splines);
        REQUIRE(found.found);
        CHECK(found.position == 0);
    }

    CHECK(scene.logs.ToolWarnings() == 2);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("more than the undo budget of 1 bytes"),
                                                StringComparison::CaseSensitive));
    CHECK(scene.TakeFullMerge());

    // 남은 하나는 지울 수 없다.
    auto last = DeleteTerrainEditLayer(world, scene.owner, splines, refusedSink);
    REQUIRE(!last);
    CHECK(last.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 3);
    CHECK(OpsWarned(scene.logs, "The last layer cannot be deleted (terrain "));
    CHECK(refusedSink.entries.IsEmpty());
    CHECK(refusedSink.destroys == 0);

    // 없는 GUID는 NotFound다(로그 없음).
    auto missing = DeleteTerrainEditLayer(world, scene.owner, OpsMissingGuid(), refusedSink);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 3);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(!scene.HasMerge());
}

// sink 기록이 두 번째 component에서 실패하면 Create는 만든 객체를 없애고(이름이 풀린다) 아무 항목도
// 넣지 않으며, Delete는 아무것도 바꾸지 않는다(예산 Warning도 없다). 객체 만들기 실패도 아무것도
// 바꾸지 않는다. 객체 없애기 실패는 Error와 그 오류이고 목록·항목은 이미 바뀌었다(호출자 Cancel).
TEST(Terrain_EditLayerOpsCreateDeleteSinkFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const Guid upper = OpsLayerGuid(OpsUpper);
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);

    OpsRecordingSink failing;
    failing.failAt = 1;
    auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, failing);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Cancelled);
    CHECK(failing.entries.Size() == 1);
    CHECK(failing.creates == 1);
    CHECK(failing.destroys == 1);
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 1);

    OpsRecordingSink noObject;
    noObject.failCreate = true;
    auto unmade = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, noObject);
    REQUIRE(!unmade);
    CHECK(unmade.Error() == ErrorCode::Cancelled);
    CHECK(noObject.entries.IsEmpty());
    CHECK(noObject.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 2);

    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};
    OpsRecordingSink failingDelete;
    failingDelete.failAt = 1;
    failingDelete.budget = 1;
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, failingDelete);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Cancelled);
    CHECK(failingDelete.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before[0]));
    CHECK(OpsSameEntry(scene.Entry(scene.regionComponent, OpsUpper), before[1]));
    CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(scene.logs.ToolErrors() == 3);
    CHECK(scene.logs.ToolWarnings() == 0);

    OpsRecordingSink keeps;
    keeps.failDestroy = true;
    auto kept = DeleteTerrainEditLayer(world, scene.owner, upper, keeps);
    REQUIRE(!kept);
    CHECK(kept.Error() == ErrorCode::Cancelled);
    CHECK(keeps.destroys == 1);
    CHECK(scene.logs.ToolErrors() == 4);
    Array<Guid> now(TerrainAllocator());
    scene.Order(now);
    CHECK(now.Size() == OpsLayerCount - 1);
    CHECK(!OpsEntryOf(world, scene.component, upper).found);
    CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(!scene.HasMerge());
}

// 목록 쓰기(EditObjects)가 실패하면 Create는 넣은 항목을 빼고 객체를 없애 byte까지 그대로이고,
// Delete는 아무것도 바꾸지 않는다. 남은 기록은 되돌려도 결과가 같다(무해). 실패 주입은 마지막
// 기록 뒤 시작한 InteractiveEdit(Busy)다.
TEST(Terrain_EditLayerOpsCreateDeleteListFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    const auto prepare = [&](OpsRecordingSink& sink) noexcept {
        sink.busyAfter = OpsClearComponents - 1;
        sink.busyWorld = &world;
        sink.busyTarget = scene.layers[OpsBase];
        sink.busyField = heightAlphaField;
    };

    OpsRecordingSink creating;
    prepare(creating);
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, creating);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Busy);
    REQUIRE(creating.busy.Cancel());
    CHECK(creating.entries.Size() == OpsClearComponents);
    CHECK(creating.destroys == 1);
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), before[index]));
    }

    CHECK(scene.logs.ToolErrors() == 1);

    OpsRecordingSink deleting;
    prepare(deleting);
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, deleting);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Busy);
    REQUIRE(deleting.busy.Cancel());
    CHECK(deleting.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 2);

    // 남은 Removed 기록을 되돌려도(항목이 이미 있다) 그대로다.
    OpsApplyEntries(world, deleting, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsFoundEntry found = OpsEntryOf(world, components[index], upper);
        REQUIRE(found.found);
        CHECK(found.position == OpsUpper);
        CHECK(OpsSameEntry(found.data, before[index]));
    }

    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 진행 중 InteractiveEdit가 있으면 Create·Delete는 아무것도 바꾸기 전에 Busy다(로그·기록·객체
// 없음).
TEST(Terrain_EditLayerOpsCreateDeleteBusy) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    OpsRecordingSink sink;
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Busy);
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), sink);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());

    CHECK(sink.entries.IsEmpty());
    CHECK(sink.creates == 0);
    CHECK(sink.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 편집 원천이 없는 component, 그 layer 항목이 없는 component(불변식 위반), 이름 pool 없는
// Registry는 Error와 오류이고 아무것도 바꾸지 않는다.
TEST(Terrain_EditLayerOpsCreateDeleteBrokenSource) {
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const Guid upper = OpsLayerGuid(OpsUpper);
    {
        OpsScene scene(OpsLayerCount, false, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(world.With<TerrainComponent>(
            scene.regionComponent,
            [](TerrainComponent& value) noexcept { value.ResetEditData(); }));
        OpsRecordingSink sink;
        auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, sink);
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::InvalidArgument);
        // 묶음 열기의 component Error와 조작의 Error 둘이다.
        CHECK(scene.logs.ToolErrors() == 2);
        const uint32 errors = scene.logs.ToolErrors();
        auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, sink);
        REQUIRE(!deleted);
        CHECK(deleted.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.logs.ToolErrors() == errors + 2);
        CHECK(sink.entries.IsEmpty());
        CHECK(sink.creates == 0);
        CHECK(sink.destroys == 0);
        Array<Guid> now(TerrainAllocator());
        scene.Order(now);
        CHECK(now.Size() == order.Size());
        CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
        CHECK(!scene.HasMerge());
    }

    {
        OpsScene scene(OpsLayerCount, false, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(world.With<TerrainComponent>(
            scene.regionComponent, [&](TerrainComponent& value) noexcept -> Result<void> {
                auto removed = value.EditData()->TryRemoveLayer(upper);
                return removed ? Result<void>::Success() : Result<void>::Failure(removed.Error());
            }));
        OpsRecordingSink sink;
        auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, sink);
        REQUIRE(!deleted);
        CHECK(scene.logs.ToolErrors() == 1);
        CHECK(sink.entries.IsEmpty());
        CHECK(sink.destroys == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount - 1);
        CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper],
                                           [](TerrainEditLayer&) noexcept {}));
    }

    {
        OpsScene scene(OpsLayerCount, false, false, false);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        OpsRecordingSink sink;
        auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, sink);
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::NotReady);
        CHECK(scene.logs.ToolErrors() == 1);
        CHECK(sink.creates == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    }
}

// 기록하지 않는 sink의 구조 함수: 만든 layer는 주인의 Inner이고, 지우면 Discard되어
// CollectInners·이름 찾기에서 빠진다(레벨 저장에 떼어 낸 layer가 남지 않는다).
TEST(Terrain_EditLayerOpsCreateDeleteDiscardSink) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(created);
    const ObjectHandle layer = OpsFindLayer(world, scene.owner, created.Value());
    CHECK(OpsIsInner(world, scene.owner, layer));
    CHECK(OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));

    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, created.Value(), sink));
    CHECK(!OpsIsInner(world, scene.owner, layer));
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    CHECK(!world.With<TerrainEditLayer>(layer, [](TerrainEditLayer&) noexcept {}));
    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}
#endif

} // namespace rocks::test::terrain_edit_layer_ops_tests_file
