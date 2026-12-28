// 지형 component 더하기 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 이웃에서 이어
// 받은 높이와 충돌 짝, 만드는 순서, 병합 예약, 한 번에 만든 지형과 같은 병합 결과, layer마다의
// 항목, 입력 거부, 편집 소스 없는 이웃, sink 실패와 색인 거부, component 붓이 덮는 칸.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_component_ops::component_add_tests_file {

namespace {

constexpr int32 AddCountX = 3;
constexpr int32 AddCountY = 2;
constexpr usize AddCount = 6;
// 한 변 상한까지 찬 지형의 component 수다(7 quad).
constexpr int32 AddLimit = TerrainSizing::MaxComponentsPerSide;
// 편집 도구로 고치지 못하는 spline layer의 높이다(새 칸이 이어 받지 않아야 한다).
constexpr uint16 AddSplineHeight = 40000;
constexpr usize AddSide = static_cast<usize>(OpsSide);
constexpr Guid AddMissingTerrain{0x6d697373696e6721ull, 2};

struct AddScene {
    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    bool ready = fixture.Ready();

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }
};

// 더하기 호출을 세고, 목록의 failAt번째(0부터)를 실패시키거나, steal이면 준비가 끝난 component를
// 이미 찬 칸 (0, 0)으로 옮겨 색인이 거부하게 하는 sink다.
class AddProbeSink final : public TerrainChangeSink {
public:
    // 안쪽 준비를 한 뒤 sectionBase를 바꾼다.
    class StealPrepare final : public TerrainComponentPrepare {
    public:
        explicit StealPrepare(TerrainComponentPrepare& target) noexcept : inner(target) {
        }

        Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
            if (auto prepared = inner.Prepare(world, component); !prepared) {
                return prepared;
            }

            return world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
                value.sectionBase = IntVec2{0, 0};
            });
        }

        TerrainComponentPrepare& inner;
    };

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    // 정해진 번호의 component를 준비한 뒤에 실패한다.
    class FailPrepare final : public TerrainComponentPrepare {
    public:
        Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
            CHECK(inner != nullptr && inner->Prepare(world, component));
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        TerrainComponentPrepare* inner = nullptr;
    };

    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override {
        ++calls;
        Array<TerrainComponentAdd> wrapped(TerrainAllocator());
        Array<StealPrepare> moved(TerrainAllocator());
        CHECK(wrapped.TryAppend(adds) && moved.TryReserve(adds.Size()));
        for (TerrainComponentAdd& add : wrapped) {
            if (steal && add.type == ObjectTypeIdOf<TerrainComponent>()) {
                (void)moved.TryPushBack(StealPrepare(*add.prepare));
                add.prepare = &moved.Last();
            }
        }

        FailPrepare failing;
        if (failAt < wrapped.Size()) {
            failing.inner = wrapped[failAt].prepare;
            wrapped[failAt].prepare = &failing;
        }

        return TerrainChangeSink::AddComponents(world, wrapped.View(), added);
    }

    usize calls = 0;
    usize failAt = OpsNeverFail;
    bool steal = false;
};

// 편집 소스 없이 자리와 크기만 정하는 준비다.
class AddBarePrepare final : public TerrainComponentPrepare {
public:
    explicit AddBarePrepare(IntVec2 key) noexcept : base{key.x * PartsQuads, key.y * PartsQuads} {
    }

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            value.sectionBase = base;
            value.componentSizeQuads = PartsQuads;
            value.subsectionSizeQuads = PartsQuads;
            value.numSubsections = 1;
        });
    }

    IntVec2 base;
};

// 도구를 거치지 않고 key 칸에 편집 소스 없는 component를 두고 예약을 비운다.
bool AddBareComponent(AddScene& scene, const Guid& guid, IntVec2 key) noexcept {
    World& world = scene.GetWorld();
    AddBarePrepare prepare(key);
    TerrainDiscardChangeSink sink;
    auto made = sink.AddComponent(world, PartsInfo(world, guid)->Owner(),
                                  ObjectTypeIdOf<TerrainComponent>(), prepare);
    TerrainMergeBatch batch;
    return made && PartsComponent(world, guid, key) == made.Value() &&
           scene.Subsystem().TakeMergeRequests(guid, batch).IsOk();
}

// 두 평면의 겹치는 열(왼쪽 평면의 마지막 열과 오른쪽 평면의 첫 열)이 같은지다.
bool AddSameColumn(const Array<uint16>& left, const Array<uint16>& right) noexcept {
    if (left.Size() != PartsVerts * PartsVerts || right.Size() != left.Size()) {
        return false;
    }

    for (usize y = 0; y < PartsVerts; ++y) {
        if (left[y * PartsVerts + PartsVerts - 1] != right[y * PartsVerts]) {
            return false;
        }
    }

    return true;
}

const PartsValues* AddFind(const Array<PartsValues>& values, IntVec2 key) noexcept {
    for (const PartsValues& part : values) {
        if (part.key == key) {
            return &part;
        }
    }

    return nullptr;
}

// layerInfo의 weight가 왼쪽 이웃과 겹치는 줄은 value이고 나머지는 0인지다.
bool AddContinuesLeft(const TerrainEditLayerData& data, const AssetId& layerInfo,
                      uint8 value) noexcept {
    const TerrainEditLayerWeights* found = data.FindWeights(layerInfo);
    if (found == nullptr || found->weights.Size() != OpsVertices) {
        return false;
    }

    for (usize index = 0; index < OpsVertices; ++index) {
        if (found->weights[index] != (index % AddSide == 0 ? value : uint8{0})) {
            return false;
        }
    }

    return true;
}

// 거부는 InvalidArgument와 Warning 하나이고, sink를 부르지 않고 지형과 예약도 그대로다.
void AddRefused(AddScene& scene, const Guid& guid, Span<const IntVec2> keys,
                const char* reason) noexcept {
    World& world = scene.GetWorld();
    const TerrainInfo* info = PartsInfo(world, guid);
    const uint64 revision = info != nullptr ? info->ComponentsRevision() : 0;
    const uint32 warnings = scene.logs.ToolWarnings();
    AddProbeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(added.TryPushBack(ObjectHandle{}));
    const auto result = AddTerrainComponents(world, guid, keys, sink, added);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
    CHECK(added.IsEmpty());
    CHECK(sink.calls == 0);
    CHECK(scene.logs.ToolWarnings() == warnings + 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView(reason)));
    CHECK(scene.logs.ToolErrors() == 0);
    if (info != nullptr) {
        CHECK(info->ComponentsRevision() == revision);
        CHECK(!scene.Subsystem().HasMergeRequests(guid));
    }
}

} // namespace

TEST(TerrainComponentOps_AddContinuesNeighbors) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, AddCountX, AddCountY);
    REQUIRE(guid != Guid{});
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, before));

    // 받은 순서와 상관없이 행 우선으로 만들고, 있는 칸은 건너뛴다.
    const IntVec2 keys[] = {{AddCountX, 1}, {0, 0}, {AddCountX, 0}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, guid, keys, sink, added));
    const TerrainInfo* info = PartsInfo(world, guid);
    REQUIRE(info != nullptr);
    REQUIRE(added.Size() == 2);
    CHECK(info->ComponentCount() == AddCount + 2);
    CHECK(info->CollisionComponentCount() == AddCount + 2);
    for (usize index = 0; index < added.Size(); ++index) {
        const IntVec2 key{AddCountX, static_cast<int32>(index)};
        CHECK(info->FindComponent(key) == added[index]);
        CHECK(info->ComponentProxy(key) == info->Owner());
        const IntVec2 base{key.x * PartsQuads, key.y * PartsQuads};
        const Vec3d place(static_cast<double>(base.x), static_cast<double>(base.y), 0.0);
        CHECK(world.With<TerrainComponent>(added[index], [&](TerrainComponent& value) noexcept {
            CHECK(value.sectionBase == base);
            CHECK(value.componentSizeQuads == PartsQuads);
            CHECK(value.RelativeLocation() == place);
        }));
        CHECK(world.With<TerrainCollisionComponent>(info->FindCollisionComponent(key),
                                                    [&](TerrainCollisionComponent& value) noexcept {
                                                        CHECK(value.sectionBase == base);
                                                        CHECK(value.RelativeLocation() == place);
                                                    }));
    }

    // 새 component만 예약한다.
    Array<ObjectHandle> requests(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, guid, PartsAllKinds, requests));
    REQUIRE(requests.Size() == added.Size());
    for (usize index = 0; index < added.Size(); ++index) {
        CHECK(requests[index] == added[index]);
        REQUIRE(scene.Subsystem().RequestMerge(guid, added[index], PartsAllKinds));
    }

    // 경계 높이가 이웃과 같고, 병합하면 같은 높이로 한 번에 만든 지형과 같다.
    REQUIRE(PartsMerge(world, guid));
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, after));
    for (int32 y = 0; y < AddCountY; ++y) {
        const PartsValues* made = AddFind(after, IntVec2{AddCountX, y});
        const PartsValues* beside = AddFind(after, IntVec2{AddCountX - 1, y});
        REQUIRE(made != nullptr && beside != nullptr);
        CHECK(AddSameColumn(beside->layerHeights, made->layerHeights));
        CHECK(AddSameColumn(beside->heights, made->heights));
    }

    for (const PartsValues& part : before) {
        const PartsValues* kept = AddFind(after, part.key);
        REQUIRE(kept != nullptr);
        CHECK(kept->component == part.component);
        CHECK(PartsSameArray(kept->layerHeights, part.layerHeights));
    }

    CHECK(PartsMatchesFresh(world, guid, AddCountX + 1, AddCountY));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(TerrainComponentOps_AddOrderFollowsConnection) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, 1, 1);
    REQUIRE(guid != Guid{});

    // 행 우선으로는 (-2, 0)이 먼저지만 (-1, 0)이 있어야 이어진다.
    const IntVec2 keys[] = {{-2, 0}, {-1, 0}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, guid, keys, sink, added));
    REQUIRE(added.Size() == 2);
    CHECK(added[0] == PartsComponent(world, guid, IntVec2{-1, 0}));
    CHECK(added[1] == PartsComponent(world, guid, IntVec2{-2, 0}));

    REQUIRE(PartsMerge(world, guid));
    Array<PartsValues> values(TerrainAllocator());
    REQUIRE(PartsRead(world, guid, values));
    REQUIRE(values.Size() == 3);
    CHECK(AddSameColumn(values[0].layerHeights, values[1].layerHeights));
    CHECK(AddSameColumn(values[1].layerHeights, values[2].layerHeights));
    // 중립 높이가 아니라 이어 받은 높이다.
    CHECK(values[0].layerHeights[0] == PartsHeight(0, 0));
}

TEST(TerrainComponentOps_AddNothing) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, AddCountX, AddCountY);
    REQUIRE(guid != Guid{});
    const IntVec2 existing[] = {{0, 0}, {1, 1}};
    AddProbeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(added.TryPushBack(ObjectHandle{}));
    CHECK(AddTerrainComponents(world, guid, existing, sink, added));
    CHECK(added.IsEmpty());
    CHECK(AddTerrainComponents(world, guid, {}, sink, added));
    CHECK(sink.calls == 0);
    CHECK(PartsInfo(world, guid)->ComponentCount() == AddCount);
    CHECK(!scene.Subsystem().HasMergeRequests(guid));
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 새 칸은 주인의 layer마다 항목을 갖는다. 도구 layer는 이웃 높이를 잇고 spline layer는 중립이며,
// 칠한 weight와 alpha는 겹치는 정점만 잇는다.
TEST(TerrainComponentOps_AddLayers) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    OpsSetHeightAlpha(world, scene.component, OpsUpper, OpsUpperHeightAlpha);
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        for (uint16& height : value.EditData()->layers[OpsSplines].heights) {
            height = AddSplineHeight;
        }
    }));

    const IntVec2 keys[] = {{1, 0}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, OpsTerrainGuid(), keys, sink, added));
    REQUIRE(added.Size() == 1);
    CHECK(OpsEntryCount(world, added[0]) == OpsLayerCount);
    const uint16 expected[OpsLayerCount] = {OpsBaseHeight, TerrainHeightCodec::DefaultHeight,
                                            OpsUpperHeight};
    for (usize layer = 0; layer < OpsLayerCount; ++layer) {
        const OpsFoundEntry entry = OpsEntryOf(world, added[0], OpsLayerGuid(layer));
        REQUIRE(entry.found);
        CHECK(entry.position == layer);
        CHECK(OpsAllHeights(entry.data, expected[layer]));
    }

    const OpsFoundEntry base = OpsEntryOf(world, added[0], OpsLayerGuid(OpsBase));
    CHECK(base.data.weights.Size() == 1 && base.data.heightAlpha.IsEmpty());
    CHECK(AddContinuesLeft(base.data, OpsGrass, OpsGrassWeight));
    CHECK(OpsEntryOf(world, added[0], OpsLayerGuid(OpsSplines)).data.weights.IsEmpty());

    const OpsFoundEntry upper = OpsEntryOf(world, added[0], OpsLayerGuid(OpsUpper));
    CHECK(upper.data.weights.Size() == 3);
    CHECK(AddContinuesLeft(upper.data, OpsGrass, OpsGrassWeight));
    CHECK(AddContinuesLeft(upper.data, OpsRock, OpsRockWeight));
    CHECK(AddContinuesLeft(upper.data, EngineTerrainHoleLayerId, OpsHoleWeight));
    const TerrainEditLayerWeights* rock = upper.data.FindWeights(OpsRock);
    REQUIRE(rock != nullptr && rock->alpha.Size() == OpsVertices);
    REQUIRE(upper.data.heightAlpha.Size() == OpsVertices);
    const uint16 blended = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend);
    for (usize index = 0; index < OpsVertices; ++index) {
        const bool isShared = index % AddSide == 0;
        CHECK(rock->alpha[index] == (isShared ? blended : TerrainAlphaCodec::PackedOpaqueAdditive));
        CHECK(upper.data.heightAlpha[index] == (isShared ? OpsUpperHeightAlpha : uint16{0}));
    }
}

// 정점마다 다른 칠이다(줄이나 칸을 잘못 읽으면 값이 다르다).
uint8 AddVariedWeight(usize index) noexcept {
    constexpr usize StepX = 7;
    constexpr usize StepY = 13;
    constexpr usize Period = 241;
    return static_cast<uint8>(1 + (index % AddSide * StepX + index / AddSide * StepY) % Period);
}

// 여덟 방향 모두 이웃과 겹치는 정점의 weight가 같다. 레벨을 다시 열 때 맞출 값이 없다.
TEST(TerrainComponentOps_AddContinuesPaint) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        for (TerrainEditLayerWeights& weights : value.EditData()->layers[OpsBase].weights) {
            for (usize index = 0; index < weights.weights.Size(); ++index) {
                weights.weights[index] = AddVariedWeight(index);
            }
        }
    }));

    const IntVec2 keys[] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, OpsTerrainGuid(), keys, sink, added));
    REQUIRE(added.Size() == 8);
    auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    REQUIRE(edit);
    auto fixed = edit.Value().Data().ReconcileSharedVertices("Terrain");
    REQUIRE(fixed);
    CHECK(fixed.Value() == 0);

    // 안쪽은 비어 있고, 모서리 이웃은 정점 하나만 받는다.
    const IntVec2 corner[] = {{1, 1}};
    const ObjectHandle diagonal = PartsComponent(world, OpsTerrainGuid(), corner[0]);
    const OpsFoundEntry entry = OpsEntryOf(world, diagonal, OpsLayerGuid(OpsBase));
    REQUIRE(entry.found);
    const TerrainEditLayerWeights* grass = entry.data.FindWeights(OpsGrass);
    REQUIRE(grass != nullptr);
    for (usize index = 0; index < OpsVertices; ++index) {
        CHECK(grass->weights[index] == (index == 0 ? AddVariedWeight(OpsVertices - 1) : uint8{0}));
    }
}

TEST(TerrainComponentOps_AddRefusals) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, AddCountX, AddCountY);
    REQUIRE(guid != Guid{});

    const IntVec2 good[] = {{AddCountX, 0}};
    AddRefused(scene, AddMissingTerrain, good, "no loaded owner");
    const IntVec2 twice[] = {{AddCountX, 0}, {AddCountX, 0}};
    AddRefused(scene, guid, twice, "listed twice");
    // 하나라도 이어지지 않으면 이어지는 칸도 만들지 않는다.
    const IntVec2 apart[] = {{AddCountX, 0}, {AddCountX + 2, 0}};
    AddRefused(scene, guid, apart, "does not touch");
    const IntVec2 far[] = {{NumericLimits<int32>::Max(), 0}};
    AddRefused(scene, guid, far, "exceed the limit");

    // 상한까지 찬 줄은 그 방향으로만 거부한다.
    TerrainDiscardChangeSink sink;
    const Guid row = PartsCreate(world, PartsParams(AddLimit, 1), {});
    REQUIRE(row != Guid{});
    const IntVec2 beyond[] = {{AddLimit, 0}};
    AddRefused(scene, row, beyond, "exceed the limit");
    const IntVec2 before[] = {{-1, 0}};
    AddRefused(scene, row, before, "exceed the limit");
    const IntVec2 beside[] = {{0, 1}};
    Array<ObjectHandle> added(TerrainAllocator());
    CHECK(AddTerrainComponents(world, row, beside, sink, added));
    CHECK(added.Size() == 1);
}

// 이미 상한을 넘은 지형은 그 범위 안에만 더할 수 있다.
TEST(TerrainComponentOps_AddInsideOversizedTerrain) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, 1, 1);
    REQUIRE(guid != Guid{});
    REQUIRE(AddBareComponent(scene, guid, IntVec2{AddLimit, 0}));
    const IntVec2 before[] = {{-1, 0}};
    AddRefused(scene, guid, before, "exceed the limit");
    const IntVec2 beyond[] = {{AddLimit + 1, 0}};
    AddRefused(scene, guid, beyond, "exceed the limit");

    const IntVec2 inside[] = {{1, 0}, {0, 1}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    CHECK(AddTerrainComponents(world, guid, inside, sink, added));
    CHECK(added.Size() == 2);
}

TEST(TerrainComponentOps_AddFarFromOrigin) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, 1, 1);
    REQUIRE(guid != Guid{});
    // 끝 정점까지 int32에 드는 마지막 칸이다.
    constexpr int32 Last = NumericLimits<int32>::Max() / PartsQuads - 1;
    const ObjectHandle first[] = {PartsComponent(world, guid, IntVec2{0, 0})};
    TerrainDiscardChangeSink sink;
    REQUIRE(RemoveTerrainComponents(world, guid, first, sink));
    REQUIRE(AddBareComponent(scene, guid, IntVec2{Last, 0}));
    const IntVec2 beyond[] = {{Last + 1, 0}};
    AddRefused(scene, guid, beyond, "too far from the terrain origin");
}

// 편집 소스가 없는 이웃의 높이는 이을 수 없다. 조용히 평평하게 만들지 않고 아무것도 더하지 않는다.
TEST(TerrainComponentOps_AddBesideMissingData) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, 1, 1);
    REQUIRE(guid != Guid{});
    REQUIRE(AddBareComponent(scene, guid, IntVec2{1, 0}));
    const IntVec2 keys[] = {{2, 0}};
    AddProbeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    const auto result = AddTerrainComponents(world, guid, keys, sink, added);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
    CHECK(added.IsEmpty());
    CHECK(sink.calls == 0);
    CHECK(!scene.Subsystem().HasMergeRequests(guid));
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(scene.logs.LastToolError().Contains(
        StringView("continue the layer data of a neighbor component")));
}

// sink가 실패하면 그 오류와 Error 하나이고, 함께 더하던 것은 하나도 남지 않는다.
TEST(TerrainComponentOps_AddSinkFailure) {
    // 첫 component, 첫 충돌 짝, 둘째 component 만들기에서 실패한다.
    for (const usize failAt : {usize{0}, usize{1}, usize{2}}) {
        AddScene scene;
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        const Guid guid = PartsCreatePattern(world, AddCountX, AddCountY);
        REQUIRE(guid != Guid{});
        AddProbeSink sink;
        sink.failAt = failAt;
        const IntVec2 keys[] = {{AddCountX, 0}, {AddCountX, 1}};
        Array<ObjectHandle> added(TerrainAllocator());
        const auto result = AddTerrainComponents(world, guid, keys, sink, added);
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::Cancelled);
        CHECK(added.IsEmpty() && sink.calls == 1);
        REQUIRE(world.Settle());
        CHECK(PartsInfo(world, guid)->ComponentCount() == AddCount);
        CHECK(!scene.Subsystem().HasMergeRequests(guid));
        CHECK(scene.logs.ToolErrors() == 1);
        // 실패한 칸과 하던 일을 알린다.
        CHECK(scene.logs.LastToolError().Contains(
            StringView(failAt == 1 ? "create a collision component" : "create a component")));
    }
}

// 색인이 받지 않은 component는 조용히 넘기지 않는다.
TEST(TerrainComponentOps_AddIndexRefusal) {
    AddScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid guid = PartsCreatePattern(world, AddCountX, AddCountY);
    REQUIRE(guid != Guid{});
    AddProbeSink sink;
    sink.steal = true;
    const IntVec2 keys[] = {{AddCountX, 0}};
    Array<ObjectHandle> added(TerrainAllocator());
    const auto result = AddTerrainComponents(world, guid, keys, sink, added);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
    CHECK(added.Size() == 1);
    CHECK(PartsInfo(world, guid)->ComponentCount() == AddCount);
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(scene.logs.LastToolError().Contains(StringView("did not accept it")));
}

TEST(TerrainBrush_ComponentKeys) {
    struct Case {
        Vec2d position;
        int32 size;
        IntVec2 first;
    };

    // 짝수 크기는 가까운 경계를, 홀수 크기는 포인터 아래 칸을 가운데에 둔다.
    const Case cases[] = {
        {Vec2d(10.0, 3.0), 1, IntVec2{1, 0}},    {Vec2d(10.0, 3.0), 2, IntVec2{0, -1}},
        {Vec2d(11.0, 4.0), 2, IntVec2{1, 0}},    {Vec2d(10.0, 3.0), 3, IntVec2{0, -1}},
        {Vec2d(-0.5, -7.0), 1, IntVec2{-1, -1}}, {Vec2d(-7.5, 7.0), 1, IntVec2{-2, 1}},
        {Vec2d(0.0, 0.0), 1, IntVec2{0, 0}}};
    for (const Case& step : cases) {
        const IntRect keys = TerrainComponentBrushKeys(step.position, PartsQuads, step.size);
        CHECK(keys.min == step.first);
        CHECK((keys.max == IntVec2{step.first.x + step.size, step.first.y + step.size}));
    }

    constexpr double Huge = 1.0e30;
    const Vec2d inside(1.0, 1.0);
    CHECK(TerrainComponentBrushKeys(inside, 0, 1) == IntRect{});
    CHECK(TerrainComponentBrushKeys(inside, PartsQuads, 0) == IntRect{});
    CHECK(TerrainComponentBrushKeys(Vec2d(platform::PlatformMath::QuietNaN<double>(), 0.0),
                                    PartsQuads, 1) == IntRect{});
    CHECK(TerrainComponentBrushKeys(Vec2d(0.0, -Huge), PartsQuads, 1) == IntRect{});
    CHECK(TerrainComponentBrushKeys(Vec2d(Huge, 0.0), PartsQuads, 1) == IntRect{});
}

} // namespace rocks::test::terrain_component_ops::component_add_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
