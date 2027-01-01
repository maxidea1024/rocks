// Actor 대신 그 정적 메시들을 인스턴스로 그리는 식생의 시험이다(Docs/Design/Foliage 9.9절
// staticMeshOnly, 9.11절 FL2f): 조각마다의 컴포넌트와 자리, 한도를 넘는 묶음, 식생 하나를 없애기,
// 빈 목록, 저장 왕복과 의존.
#include "FoliageDisplayTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <World/Component.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::foliage_piece_tests_file {

namespace {

using namespace rocks::test::foliage_display;

constexpr double Tolerance = 1.0e-3;
constexpr double Upper = 50.0;
constexpr double Side = 30.0;

void AddPlace(FoliageActorPiece& piece, const Vec3d& place) noexcept {
    CHECK(piece.transforms.TryPushBack(Transform(Quatd::Identity(), place, Vec3d::One())));
}

// 줄기 메시 둘(위아래)과 옆의 잎 메시 하나다.
void FillPieces(FoliageTypeActor& type) noexcept {
    AddPlace(type.pieces[0], Vec3d::Zero());
    AddPlace(type.pieces[0], Vec3d(0.0, 0.0, Upper));
    AddPlace(type.pieces[1], Vec3d(Side, 0.0, 0.0));
}

struct PieceGarden {
    using Fill = void (*)(FoliageTypeActor&) noexcept;

    explicit PieceGarden(WorldKind kind = WorldKind::Game, Fill fill = &FillPieces,
                         usize meshCount = 2) noexcept
        : isPublished(Publish(fill, meshCount)), rig(plants, kind) {
        REQUIRE(isPublished && rig.isReady);
        cell = rig.AddCell(IntVec2(0, 0));
    }

    bool Publish(Fill fill, usize meshCount) noexcept {
        const ObjectHandle meshes[] = {plants.Plant(), plants.AddLeafMesh()};
        return plants.AddPieceType(PieceType, Span<const ObjectHandle>(meshes).Slice(0, meshCount),
                                   fill) &&
               plants.cooked.Publish();
    }

    Vec3d PlaceOf(ObjectHandle part, int32 index) noexcept {
        Vec3d place{};
        rig.Look(part, [&](const FoliageInstancedStaticMeshComponent& value) noexcept {
            auto found = value.GetInstanceTransform(index, true);
            CHECK(found);
            place = found ? found.Value().translation : place;
        });
        return place;
    }

    AssetId MeshOf(ObjectHandle part) noexcept {
        AssetId mesh;
        rig.Look(part, [&mesh](const FoliageInstancedStaticMeshComponent& value) noexcept {
            mesh = value.GetStaticMesh().asset;
        });
        return mesh;
    }

    // index 번째 인스턴스가 보이는 식생의 묶음 안 번호다.
    uint32 PlantOf(ObjectHandle part, int32 index) noexcept {
        const auto place = rig.Foliage().FindInstance(part, index);
        CHECK(place.HasValue());
        return place ? place->index : NumericLimits<uint32>::Max();
    }

    FoliageLogs logs;
    PlantAssets plants{0x464f4c36ull};
    bool isPublished = false;
    FoliageWorldRig rig;
    ObjectHandle cell;
};

} // namespace

// 조각마다 컴포넌트가 하나이고, 식생마다 그 조각의 자리가 모두 있다.
TEST(Foliage_DisplayDrawsEveryPieceOfAPlant) {
    PieceGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 3);
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(garden.cell, block);
    REQUIRE(parts.Size() == 2);
    CHECK(rig.Count(parts[0]) == 6 && rig.Count(parts[1]) == 3);
    CHECK(garden.MeshOf(parts[0]) == asset_test::FixedId(PlantMesh));
    CHECK(garden.MeshOf(parts[1]) == asset_test::FixedId(LeafMesh));
    for (int32 plant = 0; plant < 3; ++plant) {
        const Vec3d place(plant * 10.0, 0.0, 0.0);
        CHECK((garden.PlaceOf(parts[0], plant * 2) - place).Length() < Tolerance);
        CHECK((garden.PlaceOf(parts[0], plant * 2 + 1) - place - Vec3d(0.0, 0.0, Upper)).Length() <
              Tolerance);
        CHECK((garden.PlaceOf(parts[1], plant) - place - Vec3d(Side, 0.0, 0.0)).Length() <
              Tolerance);
        CHECK(garden.PlantOf(parts[0], plant * 2 + 1) == static_cast<uint32>(plant));
        CHECK(garden.PlantOf(parts[1], plant) == static_cast<uint32>(plant));
    }

    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 식생의 회전과 크기가 조각의 자리에도 걸린다.
TEST(Foliage_DisplayTurnsPiecesWithThePlant) {
    PieceGarden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 1);
    REQUIRE(rig.world->With<FoliageCellComponent>(
        garden.cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            FoliageInstance turned = component.Blocks()[block].instances[0];
            turned.rotation =
                Quaternion<float>(0.0f, 0.0f, 0.70710678118654752f, 0.70710678118654752f);
            turned.scale = Vector3<float>(2.0f, 2.0f, 2.0f);
            return component.SetInstances(block, Span<const FoliageInstance>(&turned, 1));
        }));
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(garden.cell, block);
    REQUIRE(parts.Size() == 2);
    CHECK((garden.PlaceOf(parts[0], 1) - Vec3d(0.0, 0.0, Upper * 2.0)).Length() < Tolerance);
    CHECK((garden.PlaceOf(parts[1], 0) - Vec3d(0.0, Side * 2.0, 0.0)).Length() < Tolerance);
}

// 조각과 자리가 하나뿐이어도 그 자리의 이동, 회전, 크기를 따른다.
TEST(Foliage_DisplayKeepsTheOffsetOfASinglePiece) {
    PieceGarden garden(
        WorldKind::Game,
        [](FoliageTypeActor& type) noexcept {
            CHECK(type.pieces[0].transforms.TryPushBack(
                Transform(Quatd(0.0, 0.0, 0.70710678118654752, 0.70710678118654752),
                          Vec3d(Side, 0.0, Upper), Vec3d(2.0, 2.0, 3.0))));
        },
        1);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 2);
    REQUIRE(rig.Settle());
    const ObjectHandle part = rig.Part(garden.cell, block);
    REQUIRE(rig.Count(part) == 2);
    CHECK((garden.PlaceOf(part, 1) - Vec3d(10.0 + Side, 0.0, Upper)).Length() < Tolerance);
    rig.Look(part, [](const FoliageInstancedStaticMeshComponent& value) noexcept {
        auto found = value.GetInstanceTransform(1, true);
        REQUIRE(found);
        CHECK((found.Value().scale - Vec3d(2.0, 2.0, 3.0)).Length() < Tolerance);
        CHECK((found.Value().rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)) - Vec3d(0.0, 1.0, 0.0))
                  .Length() < Tolerance);
    });
}

// 메시로 보이던 타입을 Actor를 놓는 타입으로 다시 저장하면 메시가 없어지고, 되돌리면 다시 보인다.
TEST(Foliage_DisplayFollowsStaticMeshOnlyOfResavedType) {
    PlantAssets actors(0x464f4c3aull);
    REQUIRE(actors.AddPieceType(PieceType, {}, [](FoliageTypeActor& type) noexcept {
        type.staticMeshOnly = false;
    }) && actors.cooked.Publish());
    PlantAssets meshes(0x464f4c3bull);
    const ObjectHandle resavedMeshes[] = {meshes.Plant(), meshes.AddLeafMesh()};
    REQUIRE(meshes.AddPieceType(PieceType, resavedMeshes, &FillPieces) && meshes.cooked.Publish());

    PieceGarden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 3);
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(garden.cell, block);
    REQUIRE(parts.Size() == 2);

    REQUIRE(garden.plants.cooked.Save(actors.cooked, PieceType) && rig.Settle());
    CHECK(rig.Parts(garden.cell, block).IsEmpty() && !rig.Foliage().HasPendingInstances());
    CHECK(!rig.Foliage().FindInstance(parts[0], 0).HasValue());
    CHECK(!rig.world->With<Component>(parts[0], [](const Component&) noexcept {}));

    REQUIRE(garden.plants.cooked.Save(meshes.cooked, PieceType) && rig.Settle());
    const Array<ObjectHandle> shown = rig.Parts(garden.cell, block);
    REQUIRE(shown.Size() == 2);
    CHECK(rig.Count(shown[0]) == 6 && rig.Count(shown[1]) == 3);
    CHECK(garden.logs.Warnings() == 0 && garden.logs.Errors() == 0);
}

// 게임에서 식생 하나를 없애면 어느 조각을 가리켜도 그 식생의 인스턴스가 모두 없어진다.
TEST(Foliage_RemoveInstanceTakesEveryPiece) {
    PieceGarden garden;
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 4);
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(garden.cell, block);
    REQUIRE(parts.Size() == 2 && garden.PlantOf(parts[1], 1) == 1);
    REQUIRE(rig.Foliage().RemoveInstance(parts[1], 1));
    CHECK(rig.Count(parts[0]) == 6 && rig.Count(parts[1]) == 3);
    for (const ObjectHandle part : parts) {
        for (const uint32 plant : rig.Shown(part)) {
            CHECK(plant != 1);
        }
    }

    // 남은 인스턴스는 여전히 제 식생의 자리에 있다.
    for (int32 index = 0; index < rig.Count(parts[1]); ++index) {
        const Vec3d place(garden.PlantOf(parts[1], index) * 10.0 + Side, 0.0, 0.0);
        CHECK((garden.PlaceOf(parts[1], index) - place).Length() < Tolerance);
    }
}

// 한 컴포넌트의 한도를 넘으면 조각마다 나뉘고, 식생 하나는 두 컴포넌트에 걸치지 않는다. 식생이 줄어
// 앞 조각의 컴포넌트가 줄면 뒤 조각이 제 메시로 다시 만들어진다.
TEST(Foliage_DisplaySplitsPiecesByPlants) {
    constexpr uint32 PartLimit = 65536;
    constexpr uint32 PlantLimit = PartLimit / 2;
    PieceGarden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, PlantLimit + 1);
    REQUIRE(rig.Settle());
    const Array<ObjectHandle> parts = rig.Parts(garden.cell, block);
    REQUIRE(parts.Size() == 3);
    CHECK(rig.Count(parts[0]) == static_cast<int32>(PartLimit) && rig.Count(parts[1]) == 2);
    CHECK(rig.Count(parts[2]) == static_cast<int32>(PlantLimit) + 1);
    CHECK(garden.PlantOf(parts[1], 0) == PlantLimit && garden.PlantOf(parts[1], 1) == PlantLimit);

    constexpr uint32 First = 1;
    REQUIRE(rig.world->With<FoliageCellComponent>(
        garden.cell, [&](FoliageCellComponent& component) noexcept {
            return component.RemoveInstances(block, Span<const uint32>(&First, 1));
        }));
    REQUIRE(rig.Tick());
    const Array<ObjectHandle> fewer = rig.Parts(garden.cell, block);
    REQUIRE(fewer.Size() == 2);
    CHECK(rig.Count(fewer[0]) == static_cast<int32>(PartLimit));
    CHECK(rig.Count(fewer[1]) == static_cast<int32>(PlantLimit));
    CHECK(garden.MeshOf(fewer[1]) == asset_test::FixedId(LeafMesh));
}

// 식생 번호로 찾으면 첫 조각의 인스턴스다.
TEST(Foliage_FindDisplayedGivesTheFirstPiece) {
    PieceGarden garden(WorldKind::Editor);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 3);
    REQUIRE(rig.Settle());
    const auto shown = rig.Foliage().FindDisplayed(garden.cell, block, 2);
    REQUIRE(shown.HasValue());
    CHECK(shown->component == rig.Parts(garden.cell, block)[0] && shown->index == 2);
}

// 뽑은 것이 없는 타입은 메시가 없는 타입과 같이 한 번 알리고 보이지 않는다.
TEST(Foliage_PieceTypeWithoutPiecesWarnsOnce) {
    PieceGarden garden(WorldKind::Game, [](FoliageTypeActor&) noexcept {}, 0);
    FoliageWorldRig& rig = garden.rig;
    const uint32 block = rig.AddPlants(garden.cell, PieceType, 2);
    REQUIRE(rig.Settle() && rig.Tick());
    CHECK(rig.Parts(garden.cell, block).IsEmpty() && !rig.Foliage().HasPendingInstances());
    CHECK(garden.logs.Warnings() == 1 && garden.logs.Errors() == 0);
}

// 조각은 재질 배열 안을 가리켜야 하고, 자리는 쓸 수 있는 변환이어야 한다.
TEST(Foliage_PieceTypeValidatesPieces) {
    PlantAssets plants{0x464f4c37ull};
    const ObjectHandle mesh = plants.Plant();
    REQUIRE(plants.AddPieceType(
        PieceType, Span<const ObjectHandle>(&mesh, 1), [](FoliageTypeActor& type) noexcept {
            FoliageActorPiece& piece = type.pieces[0];
            AddPlace(piece, Vec3d::Zero());
            CHECK(type.ValidateValues() && !type.PlacesActors());
            piece.materialCount = 1;
            CHECK(type.ValidateValues().Error() == ErrorCode::InvalidArgument);
            piece.materialCount = 0;
            piece.firstMaterial = 1;
            CHECK(type.ValidateValues().Error() == ErrorCode::InvalidArgument);
            piece.firstMaterial = 0;
            piece.transforms[0].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
            CHECK(type.ValidateValues().Error() == ErrorCode::InvalidArgument);
            piece.transforms[0] = Transform{};
        }));
}

// 조각은 편집과 쿠킹 패키지에 모두 남고, 메시는 hard 의존이라 쿠킹이 따라간다.
TEST(Foliage_PiecesRoundTripWithHardMeshes) {
    PlantAssets plants{0x464f4c38ull};
    ObjectRegistry& registry = *plants.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const ObjectHandle mesh = plants.Plant();
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        auto package = NewPackage(registry, access, asset_test::FixedId(PieceType), kind);
        REQUIRE(package);
        const ObjectHandle handle = asset_test::Make<FoliageTypeActor>(
            registry, GeneratedType<FoliageTypeActor>::Id(), package.Value().Handle(), "");
        REQUIRE(asset_test::WithBorrow<FoliageTypeActor>(
            registry, handle, [&](FoliageTypeActor& type) noexcept {
                type.actorClass = ClassRef<Actor>::Of<Actor>();
                type.staticMeshOnly = true;
                auto index = registry.AddElement(access, handle, type.pieces);
                AddPlace(type.pieces[0], Vec3d(1.0, 2.0, 3.0));
                AddPlace(type.pieces[0], Vec3d(4.0, 5.0, 6.0));
                return index && registry
                                    .SetElementReference(access, handle, type.pieces, 0,
                                                         type.pieces[0].mesh, mesh)
                                    .IsOk();
            }));
        const PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        const Array<uint8> bytes =
            asset_test::Write(plants.env.allocator, registry, package.Value().Handle(), options);
        REQUIRE(!bytes.IsEmpty());
        auto contents =
            ReadPackage(plants.env.allocator, bytes.View(), asset_test::LoadOptions(kind).read);
        REQUIRE(contents && contents.Value().dependencies.Size() == 1);
        CHECK(contents.Value().dependencies[0].asset == asset_test::FixedId(PlantMesh));
        CHECK(contents.Value().dependencies[0].kind == PackageDependencyKind::Hard);
        // 이름을 다음 판이 쓰게 비운다.
        REQUIRE(registry.Discard(access, package.Value().Handle()));
        package.Value().Reset();
        REQUIRE(registry.Collect(access));
    }
}

} // namespace rocks::test::foliage_piece_tests_file
#endif
