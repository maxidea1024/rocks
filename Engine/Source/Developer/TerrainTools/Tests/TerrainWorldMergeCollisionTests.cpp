// World 병합 처리의 충돌 단계 시험이다(Docs/Design/Terrain 4.6절 5 TN3c1 세부 — 에디터 데이터
// 빌드): 높이·weight 병합 뒤 짝에 넣은 데이터(병합 높이·배치 순서 layer·칸 재질 테이블), 같은
// 데이터면 넣지 않음(Collision 예약만), 편집 뒤 다시 병합, 예약한 weight를 병합하지 못하면 만들지
// 않음, proxy mip·기본 물리 재질을 바꾼 뒤 Collision 예약, 짝 없음 Warning, 소스 실패·배치에 평면
// 없음은 오류·로그·Collision 예약 되돌림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainWeightmapAllocation.generated.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Edit/TerrainStoredGrassMap.h>
#include <Terrain/Query/TerrainHeightfieldSource.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::world_merge_collision_tests_file {

namespace {

constexpr uint64 CollisionMaterialLow = 0x636f6c6c6d617472ull;
constexpr AssetId CollisionGrassMaterial =
    AssetId{Guid{0x1000000000000011ull, CollisionMaterialLow}};
constexpr AssetId CollisionProxyMaterial =
    AssetId{Guid{0x2000000000000012ull, CollisionMaterialLow}};
constexpr double CollisionGrassFriction = 0.25;
constexpr double CollisionProxyFriction = 0.75;
// 바꾼 뒤 proxy 충돌 mip 값이다(기본 component 크기의 상한 안).
constexpr int32 CollisionChangedMip = 1;
constexpr int32 CollisionChangedSimpleMip = 2;
constexpr uint8 CollisionFullWeight = 255;
constexpr uint8 CollisionNoWeight = 0;
// 두 layer 장면(Base·Splines)이다 — 칠 weight는 Base에만 있다.
constexpr usize CollisionLayerCount = 2;
const IntVec2 CollisionKey{0, 0};
constexpr double CollisionTickStep = 1.0 / 60.0;
// 장면 proxy의 subsection 수다(OpsSpawnTerrain).
constexpr int32 CollisionSubsections = 1;
// 편집 뒤 다시 병합 시험이 Base 높이에 더하는 값이다.
constexpr uint16 CollisionRaise = 1000;
// 질의 시험의 울퉁불퉁한 Base 높이다: base + ((x · bumpX + y · bumpY) mod range) · step.
constexpr usize CollisionQueryBumpBase = 30000;
constexpr usize CollisionQueryBumpX = 37;
constexpr usize CollisionQueryBumpY = 53;
constexpr usize CollisionQueryBumpRange = 400;
constexpr usize CollisionQueryBumpStep = 8;
// 질의 점(지형 정점 공간 — 정점·대각선 양쪽·가장자리 가까이)이다.
constexpr Vec2d CollisionQueryPoints[] = {
    {0.0, 0.0},   {3.0, 7.0},     {10.25, 4.75}, {10.75, 4.25},
    {31.5, 31.5}, {47.125, 12.9}, {62.99, 0.5},  {0.5, 62.99},
};
// 칸 재질 질의의 y와 x(왼쪽 반 rock 칸·오른쪽 반 grass 칸)다.
constexpr double CollisionQueryMaterialY = 10.5;
constexpr double CollisionQueryRockX = 5.5;
constexpr double CollisionQueryGrassX = 50.5;
// 같은 double 식이라 거의 정확하다(cm).
constexpr double CollisionQueryTolerance = 1e-6;

// 충돌 값 테이블이다: grass는 물리 재질 grass, rock은 물리 재질 없음(proxy 기본 → 엔진 기본). 물은
// 횟수를 세고, layerError면 FindLayer가 그 오류로 실패한다.
class CollisionTable final : public TerrainCollisionSource {
public:
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        ++layerCalls;
        if (layerError != ErrorCode::None) {
            return Result<void>::Failure(layerError);
        }

        if (layerInfo != OpsGrass && layerInfo != OpsRock) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out = TerrainCollisionLayer{};
        if (layerInfo == OpsGrass) {
            out.physicalMaterial = CollisionGrassMaterial;
        }

        return Result<void>::Success();
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        ++materialCalls;
        out = BodyMaterial{};
        out.source = physicalMaterial;
        if (physicalMaterial == CollisionGrassMaterial) {
            out.friction = CollisionGrassFriction;
        } else if (physicalMaterial == CollisionProxyMaterial) {
            out.friction = CollisionProxyFriction;
        } else {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return Result<void>::Success();
    }

    ErrorCode layerError = ErrorCode::None;
    uint32 layerCalls = 0;
    uint32 materialCalls = 0;
};

// 모든 칠 layer 섞기 값 찾기가 실패하는 소스다(weight 병합 실패 장면).
class CollisionFailingPaint final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId&, TerrainPaintLayerBlend&) noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// 충돌 시험 장면이다: 두 layer 지형(component 하나)의 Base를 왼쪽 반 rock·오른쪽 반 grass로
// 칠하고 높이·weight를 병합해 짝에 충돌 데이터를 넣는다(ready가 거짓이면 시험이 멈춘다).
struct CollisionScene {
    CollisionScene() noexcept : scene(CollisionLayerCount, true) {
        if (!scene.ready) {
            return;
        }

        PaintHalves();
        const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
        if (info == nullptr) {
            return;
        }

        pair = info->FindCollisionComponent(CollisionKey);
        ready =
            !pair.IsNull() && Request(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    }

    // Base 칠 weight를 x가 반보다 작으면 rock, 아니면 grass로 둔다.
    void PaintHalves() noexcept {
        CHECK(scene.GetWorld().With<TerrainComponent>(
            scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
                REQUIRE(base != nullptr);
                OpsAddWeights(*base, OpsRock, CollisionNoWeight, OpsVertices, false);
                TerrainEditLayerWeights* grass = base->FindWeights(OpsGrass);
                TerrainEditLayerWeights* rock = base->FindWeights(OpsRock);
                REQUIRE(grass != nullptr && rock != nullptr);
                for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
                    const bool left = static_cast<int32>(vertex % OpsSide) < OpsSide / 2;
                    rock->weights[vertex] = left ? CollisionFullWeight : CollisionNoWeight;
                    grass->weights[vertex] = left ? CollisionNoWeight : CollisionFullWeight;
                }
            }));
    }

    bool Request(TerrainMergeKind kind) noexcept {
        return scene.Subsystem().RequestMerge(OpsTerrainGuid(), scene.component, kind).IsOk();
    }

    Result<TerrainMergeOutcome> Process() noexcept {
        return TerrainWorldMerge::Process(scene.GetWorld(), OpsTerrainGuid(), paint, collision,
                                          scene.GetWorld().Access());
    }

    // 짝의 지금 데이터다(없으면 null).
    const TerrainCollisionData* Data() noexcept {
        const TerrainCollisionData* data = nullptr;
        CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
            pair,
            [&](TerrainCollisionComponent& value) noexcept { data = value.CollisionData(); }));
        return data;
    }

    // 짝 데이터의 높이가 지금 병합 높이와 같은지다(mip 0 — 데이터가 없으면 거짓).
    bool HeightsMatchMerged() noexcept {
        const TerrainCollisionData* data = Data();
        if (data == nullptr) {
            return false;
        }

        bool same = false;
        CHECK(scene.GetWorld().With<TerrainComponent>(
            scene.component, [&](TerrainComponent& value) noexcept {
                const Array<uint16>& heights = value.EditData()->merged.heights;
                same = data->heights.Size() == heights.Size();
                for (usize vertex = 0; same && vertex < heights.Size(); ++vertex) {
                    same = data->heights[vertex] == heights[vertex];
                }
            }));
        return same;
    }

    // 남은 component 예약 종류를 보고 예약을 비운다(없으면 None).
    TerrainMergeKind TakeComponentKinds() noexcept {
        TerrainMergeBatch batch;
        if (!scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch)) {
            return TerrainMergeKind::None;
        }

        TerrainMergeKind kinds = batch.full;
        for (const TerrainMergeRequest& request : batch.components) {
            CHECK(request.component == scene.component);
            kinds = kinds | request.kind;
        }

        return kinds;
    }

    OpsScene scene;
    OpsPaintTable paint;
    CollisionTable collision;
    ObjectHandle pair{};
    bool ready = false;
};

} // namespace

// 높이·weight 병합이 짝에 충돌 데이터를 넣는다: 높이는 병합 높이(mip 0), layer는 배치 순서, 칸
// 재질은 행 우선 첫 등장 순서(rock → 엔진 기본, grass → grass 재질). Collision만 다시 예약하면
// 같은 데이터라 넣지 않는다(소스는 다시 불린다).
TEST(TerrainTools_WorldMergeCollisionBuildsThePair) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(test.Data() == nullptr);

    auto merged = test.Process();
    REQUIRE(merged);
    CHECK(merged.Value().heightComponents == 1u);
    CHECK(merged.Value().collisionComponents == 1u);
    CHECK(test.collision.layerCalls == 2u);
    CHECK(test.collision.materialCalls == 1u);
    CHECK(test.TakeComponentKinds() == TerrainMergeKind::None);

    const TerrainCollisionData* data = test.Data();
    REQUIRE(data != nullptr);
    CHECK(data->collisionSizeQuads == OpsQuads);
    CHECK(data->simpleCollisionSizeQuads == 0);
    CHECK(world.With<TerrainComponent>(test.scene.component, [&](TerrainComponent& value) noexcept {
        const Array<uint16>& heights = value.EditData()->merged.heights;
        REQUIRE(data->heights.Size() == heights.Size());
        bool same = true;
        for (usize vertex = 0; vertex < heights.Size(); ++vertex) {
            same = same && data->heights[vertex] == heights[vertex];
        }

        CHECK(same);
        REQUIRE(data->componentLayerInfos.Size() == value.weightmapLayerAllocations.Size());
        for (usize index = 0; index < data->componentLayerInfos.Size(); ++index) {
            CHECK(data->componentLayerInfos[index] ==
                  value.weightmapLayerAllocations[index].layerInfo.asset);
        }

        CHECK(data->cachedLocalBox.min == value.cachedLocalBox.min &&
              data->cachedLocalBox.max == value.cachedLocalBox.max);
    }));
    REQUIRE(data->materials.Size() == 2u);
    CHECK(data->materials[0].source.IsNull());
    CHECK(data->materials[1].source == CollisionGrassMaterial);
    CHECK(data->materials[1].friction == CollisionGrassFriction);
    CHECK(data->cellMaterials[0] == 0);
    CHECK(data->cellMaterials[static_cast<usize>(OpsQuads) - 1] == 1);

    REQUIRE(test.Request(TerrainMergeKind::Collision));
    auto again = test.Process();
    REQUIRE(again);
    CHECK(again.Value().heightComponents == 0u && again.Value().weightComponents == 0u);
    CHECK(again.Value().collisionComponents == 0u);
    CHECK(test.collision.layerCalls == 4u);
    CHECK(test.Data() == data);
    CHECK(!test.scene.HasMerge());
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

// proxy 충돌 mip·기본 물리 재질을 바꾸고 Collision을 예약하면 그 값으로 다시 만든다(크기는
// TerrainCollisionBuild::Sizes, rock 칸은 proxy 기본 재질). 높이·weight는 병합하지 않는다.
TEST(TerrainTools_WorldMergeCollisionFollowsProxyValues) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(test.Process());

    CHECK(world.With<TerrainProxy>(test.scene.owner, [](TerrainProxy& proxy) noexcept {
        proxy.collisionMipLevel = CollisionChangedMip;
        proxy.simpleCollisionMipLevel = CollisionChangedSimpleMip;
        proxy.defaultPhysicalMaterial.asset = CollisionProxyMaterial;
    }));
    REQUIRE(test.Request(TerrainMergeKind::Collision));
    auto changed = test.Process();
    REQUIRE(changed);
    CHECK(changed.Value().heightComponents == 0u && changed.Value().weightComponents == 0u);
    CHECK(changed.Value().collisionComponents == 1u);

    auto texels = TerrainComponentTexels::Create(OpsQuads, CollisionSubsections);
    REQUIRE(texels);
    const TerrainCollisionSizes sizes = TerrainCollisionBuild::Sizes(
        texels.Value(), CollisionChangedMip, CollisionChangedSimpleMip);
    REQUIRE(sizes.simpleCollisionSizeQuads > 0);
    const TerrainCollisionData* data = test.Data();
    REQUIRE(data != nullptr);
    CHECK(data->collisionSizeQuads == sizes.collisionSizeQuads);
    CHECK(data->simpleCollisionSizeQuads == sizes.simpleCollisionSizeQuads);
    CHECK(data->collisionScale == sizes.collisionScale);
    const usize complexSide = static_cast<usize>(sizes.collisionSizeQuads) + 1;
    const usize simpleSide = static_cast<usize>(sizes.simpleCollisionSizeQuads) + 1;
    CHECK(data->heights.Size() == complexSide * complexSide);
    CHECK(data->simpleHeights.Size() == simpleSide * simpleSide);
    REQUIRE(data->materials.Size() == 2u);
    CHECK(data->materials[0].source == CollisionProxyMaterial);
    CHECK(data->materials[0].friction == CollisionProxyFriction);
    CHECK(data->materials[1].source == CollisionGrassMaterial);
    CHECK(!test.scene.HasMerge());
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

// 편집 뒤 다시 병합하면(Heightmap 예약만) 새 병합 높이로 다시 만들어 넣는다.
TEST(TerrainTools_WorldMergeCollisionFollowsEdits) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(test.Process());
    REQUIRE(test.HeightsMatchMerged());
    const uint16 before = test.Data()->heights[0];

    CHECK(world.With<TerrainComponent>(test.scene.component, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
        REQUIRE(base != nullptr);
        for (uint16& height : base->heights) {
            height = static_cast<uint16>(height + CollisionRaise);
        }
    }));
    REQUIRE(test.Request(TerrainMergeKind::Heightmap));
    auto merged = test.Process();
    REQUIRE(merged);
    CHECK(merged.Value().heightComponents == 1u);
    CHECK(merged.Value().collisionComponents == 1u);
    REQUIRE(test.Data() != nullptr);
    CHECK(test.Data()->heights[0] != before);
    CHECK(test.HeightsMatchMerged());
    CHECK(!test.scene.HasMerge());
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

// 예약한 weight를 병합하지 못하면(칠 layer 소스 실패) 높이를 병합했어도 충돌을 만들지 않는다(낡은
// weight로 만들지 않는다): 충돌 소스를 부르지 않고, Error는 둘(섞기 값 없는 칠 layer·단계 weights)
// 이며, Weightmap과 Collision 예약이 돌아온다.
TEST(TerrainTools_WorldMergeCollisionWaitsForWeights) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    CollisionFailingPaint failing;
    auto failed = TerrainWorldMerge::Process(world, OpsTerrainGuid(), failing, test.collision,
                                             world.Access());
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    CHECK(test.Data() == nullptr);
    CHECK(test.collision.layerCalls == 0u);
    CHECK(test.scene.logs.ToolErrors() == 2u);
    CHECK(test.scene.logs.LastToolError().Contains(StringView("(weights)")));
    CHECK(test.TakeComponentKinds() == (TerrainMergeKind::Weightmap | TerrainMergeKind::Collision));
}

// 짝이 없는 component는 Warning을 남기고 넘긴다(병합은 구조를 바꾸지 않는다 — 실패도, 예약
// 되돌림도 아니다).
TEST(TerrainTools_WorldMergeCollisionWarnsWithoutPair) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(world.DestroyComponent(test.pair));
    REQUIRE(world.Tick(CollisionTickStep));
    const TerrainInfo* info = test.scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    REQUIRE(info->FindCollisionComponent(CollisionKey).IsNull());

    auto merged = test.Process();
    REQUIRE(merged);
    CHECK(merged.Value().heightComponents == 1u);
    CHECK(merged.Value().collisionComponents == 0u);
    CHECK(test.collision.layerCalls == 0u);
    CHECK(!test.scene.HasMerge());
    CHECK(test.scene.logs.ToolErrors() == 0);
    CHECK(test.scene.logs.ToolWarnings() == 1u);
    CHECK(test.scene.logs.LastToolWarning().Contains(StringView("has no collision component")));
}

// 소스가 실패하면 처리가 그 오류로 실패하고(Error 하나 — 단계 collision), 짝은 그대로이며
// Collision 예약만 돌아온다(높이·weight는 병합했다). 소스를 고치고 다시 처리하면 넣는다.
TEST(TerrainTools_WorldMergeCollisionSourceFailure) {
    CollisionScene test;
    REQUIRE(test.ready);
    test.collision.layerError = ErrorCode::NotFound;
    auto failed = test.Process();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    CHECK(test.Data() == nullptr);
    CHECK(test.scene.logs.ToolErrors() == 1u);
    CHECK(test.scene.logs.LastToolError().Contains(StringView("(collision)")));
    CHECK(test.TakeComponentKinds() == TerrainMergeKind::Collision);

    test.collision.layerError = ErrorCode::None;
    REQUIRE(test.Request(TerrainMergeKind::Collision));
    auto fixed = test.Process();
    REQUIRE(fixed);
    CHECK(fixed.Value().heightComponents == 0u);
    CHECK(fixed.Value().collisionComponents == 1u);
    CHECK(test.Data() != nullptr);
    CHECK(!test.scene.HasMerge());
}

// 배치에 있는데 병합 weight 평면이 없는 layer는 InvalidArgument다(0으로 두지 않는다): Error 둘
// (layer·단계), 짝은 그대로, Collision 예약이 돌아온다.
TEST(TerrainTools_WorldMergeCollisionAllocationWithoutWeights) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(test.Process());
    const TerrainCollisionData* before = test.Data();
    REQUIRE(before != nullptr);

    CHECK(world.With<TerrainComponent>(test.scene.component, [](TerrainComponent& value) noexcept {
        REQUIRE(!value.weightmapLayerAllocations.IsEmpty());
        TerrainWeightmapAllocation extra(value.weightmapLayerAllocations.GetAllocator());
        extra.layerInfo.asset = OpsSand;
        extra.textureIndex = value.weightmapLayerAllocations[0].textureIndex;
        extra.channel = value.weightmapLayerAllocations[0].channel;
        REQUIRE(value.weightmapLayerAllocations.TryPushBack(Move(extra)));
    }));
    REQUIRE(test.Request(TerrainMergeKind::Collision));
    auto failed = test.Process();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::InvalidArgument);
    CHECK(test.Data() == before);
    CHECK(test.scene.logs.ToolErrors() == 2u);
    CHECK(test.scene.logs.LastToolError().Contains(StringView("(collision)")));
    CHECK(test.TakeComponentKinds() == TerrainMergeKind::Collision);
}

// 충돌 질의(4.6절 6 TN3d)다: mip 0 복잡 형상은 병합 높이로 답하는 HeightAtLocation과 같은 값이고
// (울퉁불퉁한 Base 높이, 칸 안 여러 점), 칸 재질은 왼쪽 rock 칸이 엔진 기본(빈 id), 오른쪽 grass
// 칸이 grass 재질이다.
TEST(TerrainTools_WorldMergeCollisionQueryMatchesMergedHeights) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    CHECK(world.With<TerrainComponent>(test.scene.component, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
        REQUIRE(base != nullptr);
        for (usize vertex = 0; vertex < base->heights.Size(); ++vertex) {
            const usize x = vertex % static_cast<usize>(OpsSide);
            const usize y = vertex / static_cast<usize>(OpsSide);
            base->heights[vertex] = static_cast<uint16>(
                CollisionQueryBumpBase +
                ((x * CollisionQueryBumpX + y * CollisionQueryBumpY) % CollisionQueryBumpRange) *
                    CollisionQueryBumpStep);
        }
    }));
    REQUIRE(test.Process());
    REQUIRE(test.HeightsMatchMerged());

    TerrainWorldSubsystem& subsystem = test.scene.Subsystem();
    const Optional<Transform> frame = subsystem.TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    for (const Vec2d local : CollisionQueryPoints) {
        const Vec3d location = frame->TransformPoint(Vec3d(local.x, local.y, 0.0));
        const Optional<double> merged = subsystem.HeightAtLocation(OpsTerrainGuid(), location);
        auto collision =
            world.With<TerrainProxy>(test.scene.owner, [&](TerrainProxy& proxy) noexcept {
                return proxy.GetHeightAtLocation(location);
            });
        REQUIRE(collision);
        REQUIRE(merged.HasValue() && collision.Value().HasValue());
        CHECK(math::Abs(*merged - *collision.Value()) <= CollisionQueryTolerance);
    }

    const auto materialAt = [&](double x) noexcept {
        const Vec3d location = frame->TransformPoint(Vec3d(x, CollisionQueryMaterialY, 0.0));
        auto read = world.With<TerrainProxy>(test.scene.owner, [&](TerrainProxy& proxy) noexcept {
            return proxy.GetPhysicalMaterialAtLocation(location);
        });
        CHECK(read);
        return read ? read.Value() : Optional<AssetId>();
    };
    const Optional<AssetId> rock = materialAt(CollisionQueryRockX);
    REQUIRE(rock.HasValue());
    CHECK(rock->IsNull());
    CHECK(materialAt(CollisionQueryGrassX) == Optional<AssetId>(CollisionGrassMaterial));
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

// 머티리얼로 만든 값은 병합 높이와 칠 layer 위에 얹힌다(4.7.4절). 질의는 옮긴 높이와 출력의 물리
// 머티리얼을 준다. 병합이 다시 돌아도 다음 그림이 올 때까지 저장된 값을 쓴다.
TEST(TerrainTools_WorldMergeCollisionUsesTheMaterialMap) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    REQUIRE(test.Process());
    CHECK(test.Data() != nullptr && test.Data()->mapHash == ContentHash{});

    // 모든 정점을 local로 2 올리고, 출력의 첫 물리 머티리얼을 쓴다.
    constexpr int16 RaisedUnits = 256;
    constexpr double RaisedLocal = 2.0;
    Array<int16> offsets(TerrainAllocator());
    Array<uint8> numbers(TerrainAllocator());
    Array<AssetId> materials(TerrainAllocator());
    REQUIRE(offsets.TryResize(OpsVertices) && numbers.TryResize(OpsVertices) &&
            materials.TryPushBack(CollisionProxyMaterial));
    for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
        offsets[vertex] = RaisedUnits;
        numbers[vertex] = 1;
    }

    auto map =
        TerrainCollisionMap::TryCreate(OpsQuads, Move(offsets), Move(numbers), Move(materials));
    auto grass = TerrainGrassMap::TryCreateEmpty(OpsQuads);
    REQUIRE(map && map.Value() && grass);
    const ContentHash hash = map.Value()->Hash();
    REQUIRE(
        world.With<TerrainComponent>(test.scene.component, [&](TerrainComponent& value) noexcept {
            TerrainStoredGrassMap stored;
            stored.map = Move(grass.Value());
            stored.collision = Move(map.Value());
            CHECK(value.StoreGrassMap(Move(stored),
                                      Array<TerrainNamedGrassType>(TerrainAllocator())));
        }));
    REQUIRE(test.Request(TerrainMergeKind::Collision));
    auto merged = test.Process();
    REQUIRE(merged);
    CHECK(merged.Value().collisionComponents == 1u);
    REQUIRE(test.Data() != nullptr);
    CHECK(test.Data()->mapHash == hash);

    TerrainWorldSubsystem& subsystem = test.scene.Subsystem();
    const Optional<Transform> frame = subsystem.TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    const auto check = [&]() noexcept {
        for (const Vec2d local : CollisionQueryPoints) {
            const Vec3d location = frame->TransformPoint(Vec3d(local.x, local.y, 0.0));
            const Optional<double> edited = subsystem.HeightAtLocation(OpsTerrainGuid(), location);
            REQUIRE(edited.HasValue());
            const double raised = frame->TransformPoint(Vec3d(0.0, 0.0, RaisedLocal)).z -
                                  frame->TransformPoint(Vec3d(0.0, 0.0, 0.0)).z;
            CHECK(world.With<TerrainProxy>(test.scene.owner, [&](TerrainProxy& proxy) noexcept {
                const Optional<double> height = proxy.GetHeightAtLocation(location);
                REQUIRE(height.HasValue());
                CHECK(math::Abs(*height - *edited - raised) <= CollisionQueryTolerance);
                CHECK(proxy.GetPhysicalMaterialAtLocation(location) ==
                      Optional<AssetId>(CollisionProxyMaterial));
            }));
        }
    };
    check();

    // 높이를 깎아도 차이는 그대로 얹힌다.
    CHECK(world.With<TerrainComponent>(test.scene.component, [](TerrainComponent& value) noexcept {
        TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
        REQUIRE(base != nullptr);
        for (uint16& height : base->heights) {
            height = static_cast<uint16>(CollisionQueryBumpBase + 512);
        }
    }));
    REQUIRE(test.Request(TerrainMergeKind::Heightmap) && test.Process());
    CHECK(test.Data()->mapHash == hash);
    check();
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

// mip > 0 형상(4.6절 6)이다: 표본 간격(CSQ / 형상 칸 수)으로 나눈 격자라 형상 정점 자리의 값은 그
// 정점 높이다(복잡·단순 각자 — UE는 component 로컬 좌표를 격자 좌표로 넣어 어긋난다).
TEST(TerrainTools_WorldMergeCollisionQueryFollowsMipGrids) {
    CollisionScene test;
    REQUIRE(test.ready);
    World& world = test.scene.GetWorld();
    CHECK(world.With<TerrainComponent>(test.scene.component, [](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData* base = value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
        REQUIRE(base != nullptr);
        for (usize vertex = 0; vertex < base->heights.Size(); ++vertex) {
            const usize x = vertex % static_cast<usize>(OpsSide);
            base->heights[vertex] =
                static_cast<uint16>(CollisionQueryBumpBase + x * CollisionQueryBumpStep);
        }
    }));
    CHECK(world.With<TerrainProxy>(test.scene.owner, [](TerrainProxy& proxy) noexcept {
        proxy.collisionMipLevel = CollisionChangedMip;
        proxy.simpleCollisionMipLevel = CollisionChangedSimpleMip;
    }));
    REQUIRE(test.Process());
    const TerrainCollisionData* data = test.Data();
    REQUIRE(data != nullptr);
    REQUIRE(data->collisionSizeQuads < OpsQuads && data->simpleCollisionSizeQuads > 0);

    TerrainWorldSubsystem& subsystem = test.scene.Subsystem();
    const Optional<Transform> frame = subsystem.TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    const auto check = [&](TerrainHeightfieldSource source, int32 cells,
                           const Array<uint16>& heights) noexcept {
        const double spacing = static_cast<double>(OpsQuads) / static_cast<double>(cells);
        const usize stride = static_cast<usize>(cells) + 1;
        for (int32 vertex = 1; vertex < cells; ++vertex) {
            const double local = vertex * spacing;
            const double height = TerrainHeightCodec::ToLocalHeight(
                heights[static_cast<usize>(vertex) * stride + static_cast<usize>(vertex)]);
            const Vec3d location = frame->TransformPoint(Vec3d(local, local, 0.0));
            const double expected = frame->TransformPoint(Vec3d(local, local, height)).z;
            auto read =
                world.With<TerrainProxy>(test.scene.owner, [&](TerrainProxy& proxy) noexcept {
                    return proxy.GetHeightAtLocation(location, source);
                });
            REQUIRE(read);
            REQUIRE(read.Value().HasValue());
            CHECK(math::Abs(*read.Value() - expected) <= CollisionQueryTolerance);
        }
    };
    check(TerrainHeightfieldSource::Complex, data->collisionSizeQuads, data->heights);
    check(TerrainHeightfieldSource::Simple, data->simpleCollisionSizeQuads, data->simpleHeights);
    CHECK(test.scene.logs.ToolErrors() == 0 && test.scene.logs.ToolWarnings() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::world_merge_collision_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
