// 놓은 식생이 구운 자료에서 자기 항목을 찾는 자리(Docs/Design/Ignis 14.8.12절): 칸과 타입과 조각의
// 번호, 굽는 타입에만 켜는 정적 그림자, 칠하는 동안 비우는 해시, 게임이 없앤 식생.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Hash/ContentHash.h>
#include <Foliage/Display/FoliageMeshPiece.h>
#include <WorldIntegration/Components/BakedInstanceOrigin.h>

namespace rocks::test::foliage_baked_origin_tests_file {

namespace {

using namespace rocks::test::foliage_display;

constexpr uint64 FirstVariant = 0x7f40;

BakedInstanceOrigin OriginOf(FoliageWorldRig& rig, ObjectHandle part) noexcept {
    BakedInstanceOrigin origin;
    rig.Look(part, [&origin](const FoliageInstancedStaticMeshComponent& value) noexcept {
        origin = value.BakedOrigin();
    });
    return origin;
}

bool HasUnbaked(FoliageWorldRig& rig, ObjectHandle part) noexcept {
    bool hasUnbaked = true;
    rig.Look(part, [&hasUnbaked](const FoliageInstancedStaticMeshComponent& value) noexcept {
        hasUnbaked = value.HasUnbakedInstances();
    });
    return hasUnbaked;
}

// 옮기지 않은 메시 하나인 식생의 해시다. 굽기가 내는 값과 같은 함수로 만든다.
ContentHash HashOf(FoliageWorldRig& rig, ObjectHandle cell, uint32 block) noexcept {
    FoliageMeshPiece piece;
    CHECK(piece.transforms.TryPushBack(Transform{}));
    ContentHash hash;
    CHECK(rig.world->With<FoliageCellComponent>(
        cell, [&](const FoliageCellComponent& component) noexcept {
            hash = piece.HashPlaced(component.PlacementHash(block));
        }));
    return hash;
}

struct Forest {
    explicit Forest(WorldKind kind) noexcept
        : isPublished(plants.AddType(TreeType, [](FoliageTypeStaticMesh&) noexcept {}) &&
                      plants.cooked.Publish()),
          rig(plants, kind) {
        REQUIRE(isPublished && rig.isReady);
        cell = rig.AddCell(IntVec2(0, 0));
    }

    PlantAssets plants{0x464f4c50ull};
    bool isPublished = false;
    FoliageWorldRig rig;
    ObjectHandle cell;
};

} // namespace

// 번호는 보이는 조각의 차례가 아니라 에셋에 저장된 차례다.
TEST(Foliage_BakedOriginNamesCellTypeAndPiece) {
    PlantAssets plants(0x464f4c51ull);
    const ObjectHandle meshes[] = {plants.Plant(), plants.Plant(), plants.AddLeafMesh()};
    REQUIRE(plants.AddPieceType(PieceType, meshes, [](FoliageTypeActor& type) noexcept {
        // 0번 조각은 놓는 자리가 없어 보이지 않는다.
        const Transform place(Quatd::Identity(), Vec3d(0.0, 0.0, 50.0), Vec3d::One());
        CHECK(type.pieces[1].transforms.TryPushBack(Transform{}));
        CHECK(type.pieces[1].transforms.TryPushBack(place));
        CHECK(type.pieces[2].transforms.TryPushBack(Transform{}));
    }) && plants.cooked.Publish());
    FoliageWorldRig rig(plants);
    REQUIRE(rig.isReady);
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    const uint32 block = rig.AddPlants(cell, PieceType, 3);
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(cell, block);
    REQUIRE(parts.Size() == 2);
    const BakedInstanceOrigin trunk = OriginOf(rig, parts[0]);
    const BakedInstanceOrigin leaf = OriginOf(rig, parts[1]);
    const Guid type = asset_test::FixedId(PieceType).value;
    CHECK(trunk.component == cell && leaf.component == cell);
    CHECK(trunk.group.asset == type && leaf.group.asset == type);
    CHECK(trunk.group.part == 1 && leaf.group.part == 2);
    CHECK(trunk.group.partInstance == 0 && trunk.group.duplicate == 0);
    // 잎은 옮기지 않은 메시 하나다. 줄기는 변환이 둘이라 다르다.
    CHECK(leaf.placedHash == HashOf(rig, cell, block));
    CHECK(!(trunk.placedHash == leaf.placedHash) && !(trunk.placedHash == ContentHash{}));
}

// 굽기에서 빠지는 타입은 정적 그림자도 켜지 않는다. 밀도 배율은 충돌이 없을 때만 줄인다.
TEST(Foliage_StaticShadowOnlyForBakedTypes) {
    struct Variant {
        void (*fill)(FoliageTypeStaticMesh&) noexcept = nullptr;
        bool isBaked = false;
    };

    const Variant variants[] = {
        {[](FoliageTypeStaticMesh&) noexcept {}, true},
        {[](FoliageTypeStaticMesh& type) noexcept { type.mobility = ComponentMobility::Movable; },
         false},
        {[](FoliageTypeStaticMesh& type) noexcept {
             type.mobility = ComponentMobility::Stationary;
         },
         false},
        {[](FoliageTypeStaticMesh& type) noexcept { type.castShadow = false; }, false},
        {[](FoliageTypeStaticMesh& type) noexcept { type.castStaticShadow = false; }, false},
        {[](FoliageTypeStaticMesh& type) noexcept { type.enableDiscardOnLoad = true; }, false},
        {[](FoliageTypeStaticMesh& type) noexcept { type.enableDensityScaling = true; }, false},
        {[](FoliageTypeStaticMesh& type) noexcept {
             type.enableDensityScaling = true;
             CHECK(type.collisionProfileName.TryAssign(TreeProfile));
         },
         true},
    };
    PlantAssets plants(0x464f4c52ull);
    uint64 id = FirstVariant;
    for (const Variant& variant : variants) {
        REQUIRE(plants.AddType(id++, variant.fill));
    }

    REQUIRE(plants.cooked.Publish());
    FoliageWorldRig rig(plants);
    REQUIRE(rig.isReady);
    const ObjectHandle cell = rig.AddCell(IntVec2(0, 0));
    for (uint64 type = FirstVariant; type < id; ++type) {
        (void)rig.AddPlants(cell, type, 2);
    }

    REQUIRE(rig.Settle());
    uint32 block = 0;
    for (const Variant& variant : variants) {
        const ObjectHandle part = rig.Part(cell, block);
        REQUIRE(!part.IsNull());
        rig.Look(part, [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
            CHECK(value.CastsStaticShadow() == variant.isBaked);
        });
        const ContentHash expected = variant.isBaked ? HashOf(rig, cell, block) : ContentHash{};
        CHECK(OriginOf(rig, part).placedHash == expected);
        ++block;
    }
}

// 칠하는 동안에는 해시를 만들지 않는다. 판이 한 Tick 동안 그대로면 만든다.
TEST(Foliage_BakedOriginWaitsForEditsToSettle) {
    Forest forest(WorldKind::Editor);
    FoliageWorldRig& rig = forest.rig;
    const uint32 block = rig.AddPlants(forest.cell, TreeType, 3);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(forest.cell, block);
    const ContentHash first = HashOf(rig, forest.cell, block);
    CHECK(OriginOf(rig, part).placedHash == first && !rig.Foliage().HasPendingInstances());

    for (uint32 stroke = 0; stroke < 2; ++stroke) {
        (void)rig.AddPlants(forest.cell, TreeType, 1);
        REQUIRE(rig.Tick());
        CHECK(OriginOf(rig, part).placedHash == ContentHash{});
        CHECK(OriginOf(rig, part).component == forest.cell);
        CHECK(rig.Foliage().HasPendingInstances());
    }

    REQUIRE(rig.Tick());
    const ContentHash edited = OriginOf(rig, part).placedHash;
    CHECK(edited == HashOf(rig, forest.cell, block) && !(edited == first));
    CHECK(!rig.Foliage().HasPendingInstances());

    // 더한 것을 지우면 처음과 같은 해시다.
    REQUIRE(rig.world->With<FoliageCellComponent>(
        forest.cell, [block](FoliageCellComponent& component) noexcept -> Result<void> {
            return component.RemoveInstances(block, Span<const uint32>({4, 5}));
        }));
    REQUIRE(rig.Tick() && rig.Tick());
    CHECK(rig.Count(part) == 3 && OriginOf(rig, part).placedHash == first);
}

// 게임에서 놓은 식생은 구운 것이고, 하나를 없애도 그렇다.
TEST(Foliage_BakedOriginStaysWhenPlayRemovesPlants) {
    Forest forest(WorldKind::Tryout);
    FoliageWorldRig& rig = forest.rig;
    const uint32 block = rig.AddPlants(forest.cell, TreeType, 3);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(forest.cell, block);
    const ContentHash placed = OriginOf(rig, part).placedHash;
    CHECK(!HasUnbaked(rig, part) && placed == HashOf(rig, forest.cell, block));
    REQUIRE(rig.Foliage().RemoveInstance(part, 1));
    CHECK(rig.Count(part) == 2 && !HasUnbaked(rig, part));
    CHECK(OriginOf(rig, part).placedHash == placed);

    // 다시 놓아도 게임이 더한 것으로 세지 않는다.
    (void)rig.AddPlants(forest.cell, TreeType, 1);
    REQUIRE(rig.Tick());
    CHECK(rig.Count(part) == 4 && !HasUnbaked(rig, part));
}

} // namespace rocks::test::foliage_baked_origin_tests_file
#endif
