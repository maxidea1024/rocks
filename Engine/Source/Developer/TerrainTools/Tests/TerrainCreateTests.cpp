// 새 지형 만들기 시험이다(Docs/Design/Terrain 10장 TN2d3 — 에디터 데이터 빌드): 크기 경계와 입력
// 거부(아무것도 만들지 않음), 만든 지형의 등록·proxy 값·칠 layer 순서·기본 layer, component 경계 줄
// 높이, Actor 자리(가운데 맞춤·회전·scale), 전체 병합 예약과 병합 처리 뒤 높이, 실패(이름 pool·지형
// 색인 없음, Spawn 거부, 준비 실패 뒤 남는 Actor 없음).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::create_tests_file {

// 작은 지형이다: subsection 7 quad 하나 → component 7 quad, 2 × 2 component.
inline constexpr int32 CreateSubsectionQuads = 7;
inline constexpr int32 CreateComponents = 2;
// 정사각이 아닌 지형의 X component 수다(3 × 2 — 행 우선 순서와 X·Y 반 크기를 따로 본다).
inline constexpr int32 CreateWideComponents = 3;
// 가운데 맞춤 나눗수다(UE Offset — 한 변 quad 수 / 2.0).
inline constexpr double CreateCenterDivisor = 2.0;
// 단위가 아닌 회전의 성분이다(길이 √0.5).
inline constexpr double CreateNonUnitComponent = 0.5;
// 큰 subsection과 그 한 변 component 상한이다(255 × 2 = 510 quad → ⌊8191 / 510⌋ = 16).
inline constexpr int32 CreateLargeSubsectionQuads = 255;
inline constexpr int32 CreateLargeSubsections = 2;
inline constexpr int32 CreateLargeLimit = 16;
// 작은 component(7 quad)의 한 변 상한이다(⌊8191 / 7⌋ = 1170 > 256).
inline constexpr int32 CreateSmallLimit = TerrainSizing::MaxComponentsPerSide;
// 시험 높이 무늬다(정점마다 다른 값).
inline constexpr uint16 CreateHeightBase = 30000;
inline constexpr uint16 CreateHeightStepX = 37;
inline constexpr uint16 CreateHeightStepY = 401;
// 자리 시험 값이다(cm).
inline constexpr double CreateLocationX = 1000.0;
inline constexpr double CreateLocationY = -500.0;
inline constexpr double CreateLocationZ = 250.0;
inline constexpr double CreateTolerance = 1.0e-6;
// 회전 시험 값이다(Z축 90도)와 비균일 scale이다.
inline constexpr double CreateQuarterTurn = math::HalfPi<double>;
inline constexpr double CreateScaleX = 50.0;
inline constexpr double CreateScaleY = 200.0;
inline constexpr double CreateScaleZ = 3.0;
// 시험 지형 머티리얼이다(있는 에셋이 아니어도 된다 — 참조만 적는다).
inline constexpr AssetId CreateMaterial{Guid{0x7465727261696e4dull, 1}};

// 시험 장면이다: 로그를 먼저 설치하고 이름 pool과 지형 색인이 있는 편집 World를 둔다.
struct CreateScene {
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

TerrainCreateParams CreateSmallParams() noexcept {
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = CreateSubsectionQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = CreateComponents;
    params.sizing.componentCountY = CreateComponents;
    return params;
}

// 지형 전체 높이 무늬다(행 우선).
void CreateHeights(const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    const usize width = static_cast<usize>(sizing.VertexCountX());
    const usize height = static_cast<usize>(sizing.VertexCountY());
    REQUIRE(out.TryResize(width * height));
    for (usize y = 0; y < height; ++y) {
        for (usize x = 0; x < width; ++x) {
            out[y * width + x] = static_cast<uint16>(CreateHeightBase + x * CreateHeightStepX +
                                                     y * CreateHeightStepY);
        }
    }
}

// 만든 지형의 GUID다(읽지 못하면 null과 시험 실패).
Guid CreateTerrainGuidOf(World& world, ObjectHandle terrain) noexcept {
    Guid guid;
    CHECK(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept { guid = owner.terrainGuid; }));
    return guid;
}

bool CreateNear(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Abs(left.x - right.x) < CreateTolerance &&
           math::Abs(left.y - right.y) < CreateTolerance &&
           math::Abs(left.z - right.z) < CreateTolerance;
}

// 거부는 InvalidArgument와 Warning 하나이고 아무것도 만들지 않는다.
void CreateRefused(CreateScene& scene, const TerrainCreateParams& params,
                   Span<const uint16> heights, const char* prefix) noexcept {
    const uint32 warnings = scene.logs.ToolWarnings();
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrain(scene.GetWorld(), params, heights, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == warnings + 1);
    CHECK(OpsWarned(scene.logs, prefix));
    CHECK(scene.Subsystem().InfoCount() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 크기 경계: subsection 7·255, subsection 수 1·2, 한 변 component 수 1과 상한(510 quad면 16은
// 되고 17은 거부, 7 quad면 256은 되고 257은 크기 범위 거부 — TerrainSizing 상한 256). 허용 밖
// subsection quad·subsection 수·0 component는 거부다.
TEST(Terrain_CreateTerrainSizeLimits) {
    CreateScene scene;
    REQUIRE(scene.ready);
    TerrainCreateParams params = CreateSmallParams();
    params.sizing.subsectionSizeQuads = CreateSubsectionQuads + 1;
    CreateRefused(scene, params, {}, "Cannot create a terrain: the size is out of range");
    params = CreateSmallParams();
    params.sizing.numSubsections = TerrainSizing::MaxNumSubsections + 1;
    CreateRefused(scene, params, {}, "Cannot create a terrain: the size is out of range");
    params = CreateSmallParams();
    params.sizing.componentCountY = 0;
    CreateRefused(scene, params, {}, "Cannot create a terrain: the size is out of range");

    params = CreateSmallParams();
    params.sizing.componentCountX = CreateSmallLimit + 1;
    params.sizing.componentCountY = 1;
    CreateRefused(scene, params, {}, "Cannot create a terrain: the size is out of range");
    params.sizing.subsectionSizeQuads = CreateLargeSubsectionQuads;
    params.sizing.numSubsections = CreateLargeSubsections;
    params.sizing.componentCountX = 1;
    params.sizing.componentCountY = CreateLargeLimit + 1;
    CreateRefused(scene, params, {}, "Cannot create a terrain: 1 x 17 components of 510 quads");

    TerrainDiscardChangeSink sink;
    params.sizing.componentCountY = CreateLargeLimit;
    auto large = CreateTerrain(scene.GetWorld(), params, {}, sink);
    REQUIRE(large);
    const TerrainInfo* largeInfo =
        scene.Subsystem().FindInfo(CreateTerrainGuidOf(scene.GetWorld(), large.Value()));
    REQUIRE(largeInfo != nullptr);
    CHECK(largeInfo->ComponentCount() == static_cast<usize>(CreateLargeLimit));
    CHECK(largeInfo->ComponentSizeQuads() == CreateLargeSubsectionQuads * CreateLargeSubsections);

    params = CreateSmallParams();
    params.sizing.componentCountX = CreateSmallLimit;
    params.sizing.componentCountY = 1;
    auto small = CreateTerrain(scene.GetWorld(), params, {}, sink);
    REQUIRE(small);
    const TerrainInfo* smallInfo =
        scene.Subsystem().FindInfo(CreateTerrainGuidOf(scene.GetWorld(), small.Value()));
    REQUIRE(smallInfo != nullptr);
    CHECK(smallInfo->ComponentCount() == static_cast<usize>(CreateSmallLimit));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 입력 거부: 높이 길이, 유한하지 않은 자리, 단위가 아닌 회전, 0 scale, None 칠 layer 이름,
// 대소문자만 다른 같은 이름. 모두 아무것도 만들지 않는다.
TEST(Terrain_CreateTerrainRefusals) {
    CreateScene scene;
    REQUIRE(scene.ready);
    TerrainCreateParams params = CreateSmallParams();
    Array<uint16> heights(TerrainAllocator());
    CreateHeights(params.sizing, heights);
    CreateRefused(scene, params, heights.View().Mid(1),
                  "Cannot create a terrain: the height data has 224 values");

    params.location.x = platform::PlatformMath::QuietNaN<double>();
    CreateRefused(scene, params, {}, "Cannot create a terrain: the location, rotation or scale");
    params = CreateSmallParams();
    params.rotation = Quatd(0.0, 0.0, CreateNonUnitComponent, CreateNonUnitComponent);
    CreateRefused(scene, params, {}, "Cannot create a terrain: the location, rotation or scale");
    params = CreateSmallParams();
    params.scale.y = 0.0;
    CreateRefused(scene, params, {}, "Cannot create a terrain: the scale has a zero axis");

    params = CreateSmallParams();
    const TerrainCreateTargetLayer unnamed[] = {{scene.fixture.Intern("Grass"), OpsGrass},
                                                {Name{}, OpsRock}};
    params.targetLayers = Span<const TerrainCreateTargetLayer>(unnamed);
    CreateRefused(scene, params, {}, "Cannot create a terrain: a paint layer has no name");
    const TerrainCreateTargetLayer twice[] = {{scene.fixture.Intern("Grass"), OpsGrass},
                                              {scene.fixture.Intern("Rock"), OpsRock},
                                              {scene.fixture.Intern("grass"), OpsSand}};
    params.targetLayers = Span<const TerrainCreateTargetLayer>(twice);
    CreateRefused(scene, params, {},
                  "Cannot create a terrain: paint layers 0 and 2 have the same name");
    // layer info가 없는 것은 여럿이어도 된다.
    const TerrainCreateTargetLayer shared[] = {{scene.fixture.Intern("Grass"), AssetId{}},
                                               {scene.fixture.Intern("Rock"), OpsRock},
                                               {scene.fixture.Intern("Sand"), AssetId{}},
                                               {scene.fixture.Intern("Stone"), OpsRock}};
    params.targetLayers = Span<const TerrainCreateTargetLayer>(shared);
    CreateRefused(scene, params, {},
                  "Cannot create a terrain: paint layers 1 and 3 share a layer info");
}

// 만든 지형(3 × 2 component): 색인 등록(주인·component 수·칸 범위·크기), proxy 값, 칠 layer 순서와
// layerInfo, 기본 layer 하나("Layer"·TerrainStandardLayer_0·보임·잠기지 않음·alpha 1),
// component마다 그 칸 높이(경계 줄은 이웃과 같은 값), Actor 자리(X·Y 따로 가운데 맞춤), 전체 병합
// 예약, 병합 처리 뒤 병합 높이 = 가져온 높이와 높이 질의.
TEST(Terrain_CreateTerrain) {
    CreateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainCreateParams params = CreateSmallParams();
    params.sizing.componentCountX = CreateWideComponents;
    params.location = Vec3d(CreateLocationX, CreateLocationY, CreateLocationZ);
    const TerrainCreateTargetLayer layers[] = {{scene.fixture.Intern("Rock"), OpsRock},
                                               {scene.fixture.Intern("Grass"), OpsGrass},
                                               {scene.fixture.Intern("Sand"), AssetId{}}};
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
    params.material = CreateMaterial;
    Array<uint16> heights(TerrainAllocator());
    CreateHeights(params.sizing, heights);

    TerrainDiscardChangeSink sink;
    auto created = CreateTerrain(world, params, heights.View(), sink);
    REQUIRE(created);
    const ObjectHandle terrain = created.Value();
    const Guid guid = CreateTerrainGuidOf(world, terrain);
    CHECK(guid != Guid{});

    ObjectHandle layer{};
    CHECK(world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        CHECK(owner.componentSizeQuads == CreateSubsectionQuads);
        CHECK(owner.subsectionSizeQuads == CreateSubsectionQuads);
        CHECK(owner.numSubsections == 1);
        CHECK(owner.terrainMaterial.asset == CreateMaterial);
        REQUIRE(owner.targetLayers.Count() == 3);
        usize index = 0;
        for (const auto& entry : owner.targetLayers) {
            CHECK(entry.key == layers[index].name);
            CHECK(entry.value.layerInfo.asset == layers[index].layerInfo);
            ++index;
        }

        REQUIRE(owner.editLayers.Size() == 1);
        layer = owner.editLayers[0];
    }));
    REQUIRE(!layer.IsNull());
    CHECK(OpsObjectNamed(world, layer, "TerrainStandardLayer_0"));
    CHECK(OpsLayerNameText(world, layer, "Layer"));
    Guid layerGuid;
    CHECK(world.With<TerrainEditLayer>(layer, [&](TerrainEditLayer& value) noexcept {
        layerGuid = value.guid;
        CHECK(value.visible);
        CHECK(!value.locked);
        CHECK(value.heightAlpha == 1.0f);
        CHECK(value.weightAlpha == 1.0f);
    }));
    CHECK(layerGuid != Guid{});

    const TerrainInfo* info = scene.Subsystem().FindInfo(guid);
    REQUIRE(info != nullptr);
    CHECK(info->Owner() == terrain);
    CHECK(info->ComponentSizeQuads() == CreateSubsectionQuads);
    CHECK(info->ComponentCount() == static_cast<usize>(CreateWideComponents * CreateComponents));
    CHECK(info->CollisionComponentCount() == info->ComponentCount());
    IntVec2 minimum;
    IntVec2 maximum;
    REQUIRE(info->ComponentBounds(minimum, maximum));
    CHECK((minimum == IntVec2{0, 0}));
    CHECK((maximum == IntVec2{CreateWideComponents - 1, CreateComponents - 1}));

    // component마다 그 칸 높이(경계 줄 포함)와 항목 하나.
    const usize width = static_cast<usize>(params.sizing.VertexCountX());
    const usize side = static_cast<usize>(CreateSubsectionQuads) + 1;
    for (int32 cy = 0; cy < CreateComponents; ++cy) {
        for (int32 cx = 0; cx < CreateWideComponents; ++cx) {
            const ObjectHandle component = info->FindComponent(IntVec2{cx, cy});
            REQUIRE(!component.IsNull());
            CHECK(OpsEntryCount(world, component) == 1);
            // 칸마다 같은 sectionBase의 충돌 짝(데이터는 첫 병합이 넣는다 — 4.6절 5).
            const ObjectHandle pair = info->FindCollisionComponent(IntVec2{cx, cy});
            REQUIRE(!pair.IsNull());
            CHECK(world.With<TerrainCollisionComponent>(
                pair, [&](TerrainCollisionComponent& value) noexcept {
                    CHECK((value.sectionBase ==
                           IntVec2{cx * CreateSubsectionQuads, cy * CreateSubsectionQuads}));
                    CHECK(value.CollisionData() == nullptr);
                }));
            CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                CHECK((value.sectionBase ==
                       IntVec2{cx * CreateSubsectionQuads, cy * CreateSubsectionQuads}));
                const TerrainEditLayerData* entry = value.EditData()->FindLayer(layerGuid);
                REQUIRE(entry != nullptr);
                CHECK(entry->weights.IsEmpty());
                CHECK(entry->heightAlpha.IsEmpty());
                for (usize y = 0; y < side; ++y) {
                    for (usize x = 0; x < side; ++x) {
                        const usize global =
                            (static_cast<usize>(cy * CreateSubsectionQuads) + y) * width +
                            static_cast<usize>(cx * CreateSubsectionQuads) + x;
                        if (entry->heights[y * side + x] != heights[global]) {
                            CHECK(entry->heights[y * side + x] == heights[global]);
                            return;
                        }
                    }
                }
            }));
        }
    }

    // 가운데 맞춤: (21, 14) quad × 100 cm의 반을 축마다 뺀다.
    const Optional<Transform> frame = scene.Subsystem().TerrainToWorld(guid);
    REQUIRE(frame.HasValue());
    const double halfX = static_cast<double>(params.sizing.QuadCountX()) / CreateCenterDivisor *
                         TerrainCreateParams::DefaultScale;
    const double halfY = static_cast<double>(params.sizing.QuadCountY()) / CreateCenterDivisor *
                         TerrainCreateParams::DefaultScale;
    CHECK(halfX != halfY);
    CHECK(CreateNear(frame.Value().translation,
                     Vec3d(CreateLocationX - halfX, CreateLocationY - halfY, CreateLocationZ)));
    CHECK(CreateNear(frame.Value().scale,
                     Vec3d(TerrainCreateParams::DefaultScale, TerrainCreateParams::DefaultScale,
                           TerrainCreateParams::DefaultScale)));

    // 전체 병합 예약, 처리 뒤 병합 높이 = 가져온 높이.
    REQUIRE(scene.Subsystem().HasMergeRequests(guid));
    TerrainMergeBatch batch;
    REQUIRE(scene.Subsystem().TakeMergeRequests(guid, batch));
    CHECK(batch.full == (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    REQUIRE(scene.Subsystem().RequestFullMerge(guid, batch.full));
    OpsNoPaintLayers paintLayers;
    auto mergedOutcome = TerrainWorldMerge::Process(world, guid, paintLayers,
                                                    TerrainTestCollision(), world.Access());
    REQUIRE(mergedOutcome);
    // 첫 병합이 모든 짝에 충돌 데이터를 넣는다.
    CHECK(mergedOutcome.Value().collisionComponents == info->CollisionComponentCount());
    {
        TerrainDiscardChangeSink readSink;
        auto edit = TerrainWorldEdit::Open(world, guid, readSink);
        REQUIRE(edit);
        Array<uint16> merged(TerrainAllocator());
        REQUIRE(merged.TryResize(heights.Size()));
        const TerrainVertexRect whole{
            IntVec2{0, 0}, IntVec2{params.sizing.QuadCountX(), params.sizing.QuadCountY()}};
        REQUIRE(edit.Value().Data().ReadMergedHeights(whole, merged.View()));
        CHECK(OpsSameHeights(merged, heights));
    }

    const IntVec2 probe{CreateSubsectionQuads + 1, CreateSubsectionQuads};
    const Optional<float> sampled = scene.Subsystem().SampleHeight(guid, probe);
    REQUIRE(sampled.HasValue());
    CHECK(sampled.Value() ==
          TerrainHeightCodec::ToLocalHeight(
              heights[static_cast<usize>(probe.y) * width + static_cast<usize>(probe.x)]));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 빈 높이는 모두 32768이다. subsection 2개(component 14 quad)와 회전·비균일 scale의 Actor 자리는
// location + 회전(scale · (−X·CSQ/2, −Y·CSQ/2, 0))이다(UE Offset).
TEST(Terrain_CreateTerrainDefaultHeightsAndPlacement) {
    CreateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainCreateParams params = CreateSmallParams();
    params.sizing.numSubsections = TerrainSizing::MaxNumSubsections;
    params.sizing.componentCountY = 1;
    params.location = Vec3d(CreateLocationX, CreateLocationY, CreateLocationZ);
    auto rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), CreateQuarterTurn);
    REQUIRE(rotation);
    params.rotation = rotation.Value();
    params.scale = Vec3d(CreateScaleX, CreateScaleY, CreateScaleZ);
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrain(world, params, {}, sink);
    REQUIRE(created);
    const Guid guid = CreateTerrainGuidOf(world, created.Value());
    const TerrainInfo* info = scene.Subsystem().FindInfo(guid);
    REQUIRE(info != nullptr);
    CHECK(info->ComponentSizeQuads() == CreateSubsectionQuads * TerrainSizing::MaxNumSubsections);
    for (int32 cx = 0; cx < CreateComponents; ++cx) {
        const ObjectHandle component = info->FindComponent(IntVec2{cx, 0});
        REQUIRE(!component.IsNull());
        CHECK(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData()->layers.Size() == 1);
            for (const uint16 height : value.EditData()->layers[0].heights) {
                if (height != TerrainHeightCodec::DefaultHeight) {
                    CHECK(height == TerrainHeightCodec::DefaultHeight);
                    return;
                }
            }
        }));
    }

    // 회전 Z 90도: (x, y) → (−y, x). 반 크기 (−14, −7) quad × scale (50, 200) = (−700, −1400) →
    // (1400, −700).
    const double halfX =
        static_cast<double>(params.sizing.QuadCountX()) / CreateCenterDivisor * CreateScaleX;
    const double halfY =
        static_cast<double>(params.sizing.QuadCountY()) / CreateCenterDivisor * CreateScaleY;
    const Optional<Transform> frame = scene.Subsystem().TerrainToWorld(guid);
    REQUIRE(frame.HasValue());
    CHECK(CreateNear(frame.Value().translation,
                     Vec3d(CreateLocationX + halfY, CreateLocationY - halfX, CreateLocationZ)));
    CHECK(CreateNear(frame.Value().scale, params.scale));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 준비 뒤 지형 GUID를 stolen(크기가 다른 지형의 것)으로 바꿔 등록이 거부되게 하는 sink다(기본
// SpawnActors·DestroyActors — 없앤 수를 센다).
class CreateStealGuidSink final : public TerrainChangeSink {
public:
    Guid stolen;
    ObjectHandle actor{};
    uint32 destroyed = 0;

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override {
        CHECK(spawns.Size() == 1);
        Stealing stealing;
        stealing.inner = spawns[0].prepare;
        stealing.owner = this;
        const TerrainActorSpawn wrapped[] = {{spawns[0].type, spawns[0].params, &stealing}};
        return TerrainChangeSink::SpawnActors(world, wrapped, spawned);
    }

    Result<void> DestroyActors(World& world, Span<const ObjectHandle> targets) noexcept override {
        destroyed += static_cast<uint32>(targets.Size());
        return TerrainChangeSink::DestroyActors(world, targets);
    }

private:
    class Stealing final : public TerrainSpawnPrepare {
    public:
        TerrainSpawnPrepare* inner = nullptr;
        CreateStealGuidSink* owner = nullptr;

        Result<void> Prepare(World& world, ObjectHandle spawned) noexcept override {
            owner->actor = spawned;
            if (auto prepared = inner->Prepare(world, spawned); !prepared) {
                return prepared;
            }

            return world.With<Terrain>(
                spawned, [this](Terrain& value) noexcept { value.terrainGuid = owner->stolen; });
        }
    };
};

// 준비 뒤 실패를 주입하는 sink다(기본 SpawnActors에 실패하는 준비를 넘긴다).
class CreateFailingSink final : public TerrainChangeSink {
public:
    ObjectHandle actor{};
    ObjectHandle layer{};

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        (void)change;
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override {
        CHECK(spawns.Size() == 1);
        Failing failing;
        failing.inner = spawns[0].prepare;
        failing.owner = this;
        const TerrainActorSpawn wrapped[] = {{spawns[0].type, spawns[0].params, &failing}};
        return TerrainChangeSink::SpawnActors(world, wrapped, spawned);
    }

private:
    class Failing final : public TerrainSpawnPrepare {
    public:
        TerrainSpawnPrepare* inner = nullptr;
        CreateFailingSink* owner = nullptr;

        Result<void> Prepare(World& world, ObjectHandle spawned) noexcept override {
            owner->actor = spawned;
            if (auto prepared = inner->Prepare(world, spawned); !prepared) {
                return prepared;
            }

            CHECK(world.With<Terrain>(spawned, [this](Terrain& value) noexcept {
                if (!value.editLayers.IsEmpty()) {
                    owner->layer = value.editLayers[0];
                }
            }));
            return Result<void>::Failure(ErrorCode::Cancelled);
        }
    };
};

// 준비가 실패하면 Actor를 파괴 요청하고 그 오류와 원인 Error 하나다(등록·병합 예약 없음). 정리
// 뒤(Settle·수집) Actor와 기본 layer는 남지 않는다.
TEST(Terrain_CreateTerrainPrepareFailure) {
    CreateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    CreateFailingSink sink;
    auto created = CreateTerrain(world, CreateSmallParams(), {}, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Cancelled);
    REQUIRE(!sink.actor.IsNull());
    CHECK(world.IsPendingDestroy(sink.actor));
    CHECK(scene.Subsystem().InfoCount() == 0);
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(scene.logs.LastToolError() ==
          StringView("Terrain creation could not finish spawning the terrain owner: Cancelled"));
    CHECK(scene.logs.ToolWarnings() == 0);

    REQUIRE(!sink.layer.IsNull());
    // 파괴 큐는 Settle이 정리하고 주인 없는 기본 layer 객체 회수는 수집이 한다.
    REQUIRE(world.Settle());
    REQUIRE(TerrainTestCollect(world));
    CHECK(!world.With<Terrain>(sink.actor, [](Terrain& value) noexcept { (void)value; }));
    CHECK(!world.With<TerrainEditLayer>(sink.layer,
                                        [](TerrainEditLayer& value) noexcept { (void)value; }));
    CHECK(scene.Subsystem().InfoCount() == 0);
}

// Spawn이 거부하면(Level이 아닌 손잡이 — StaleHandle) 그 오류와 원인 Error 하나이고 새 지형은
// 없다.
TEST(Terrain_CreateTerrainSpawnFailure) {
    CreateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink sink;
    auto first = CreateTerrain(world, CreateSmallParams(), {}, sink);
    REQUIRE(first);
    TerrainCreateParams params = CreateSmallParams();
    params.level = first.Value();
    auto created = CreateTerrain(world, params, {}, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::StaleHandle);
    CHECK(scene.Subsystem().InfoCount() == 1);
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(scene.logs.LastToolError() ==
          StringView("Terrain creation could not spawn the terrain owner: StaleHandle"));
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 등록 확인 실패(8.5절 TN2d3·5.7절 TN2d4d): 만든 지형이 색인에 들지 못하면(크기가 다른 지형의 GUID
// — 등록 hook Error) 원인 Error와 sink DestroyActor(기본 sink는 파괴 요청)·InvalidArgument다. 있던
// 지형은 그대로다.
TEST(Terrain_CreateTerrainRegistrationFailure) {
    CreateScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink discard;
    TerrainCreateParams wide = CreateSmallParams();
    wide.sizing.subsectionSizeQuads = CreateLargeSubsectionQuads;
    auto first = CreateTerrain(world, wide, {}, discard);
    REQUIRE(first);
    const uint32 errorsBefore = scene.logs.Errors();

    CreateStealGuidSink sink;
    sink.stolen = CreateTerrainGuidOf(world, first.Value());
    auto created = CreateTerrain(world, CreateSmallParams(), {}, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::InvalidArgument);
    CHECK(sink.destroyed == 1);
    REQUIRE(!sink.actor.IsNull());
    CHECK(world.IsPendingDestroy(sink.actor));
    CHECK(scene.Subsystem().InfoCount() == 1);
    const TerrainInfo* info = scene.Subsystem().FindInfo(sink.stolen);
    CHECK(info != nullptr && info->Owner() == first.Value());
    CHECK(scene.logs.Errors() > errorsBefore);
    CHECK(scene.logs.ToolErrors() == 1);
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 이름 pool이 없는 World는 NotReady, 지형 색인이 없는 World는 NotFound다(둘 다 Error 하나이고
// 아무것도 만들지 않는다).
TEST(Terrain_CreateTerrainWorldNotReady) {
    {
        TerrainTestLogs logs;
        TerrainTestWorld fixture(WorldKind::Editor, true, false);
        REQUIRE(fixture.Ready());
        TerrainDiscardChangeSink sink;
        auto created = CreateTerrain(*fixture.world, CreateSmallParams(), {}, sink);
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::NotReady);
        CHECK(fixture.Subsystem()->InfoCount() == 0);
        CHECK(logs.ToolErrors() == 1);
        CHECK(logs.LastToolError() ==
              StringView("Cannot create a terrain: the world object registry has no name pool"));
    }

    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor, false, true);
    REQUIRE(fixture.Ready());
    REQUIRE(fixture.Subsystem() == nullptr);
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrain(*fixture.world, CreateSmallParams(), {}, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::NotFound);
    CHECK(logs.ToolErrors() == 1);
    CHECK(logs.LastToolError() ==
          StringView("Cannot create a terrain: the world has no terrain subsystem"));
    CHECK(logs.ToolWarnings() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::create_tests_file
#endif
