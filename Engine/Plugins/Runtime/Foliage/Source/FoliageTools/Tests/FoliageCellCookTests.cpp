// 식생 칸 쿠커의 시험(Docs/Design/Foliage 8.8절): 편집과 쿠킹의 식생이 같은지, 전용 서버와 없는
// 타입, 키의 입력, 레벨 쿠킹의 끝단, 저장한 칸의 스트리밍 크기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageCellCookTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>

namespace rocks::test::foliage_cell_cook_tests_file {

namespace {

using namespace foliage_cell_cook;

constexpr uint32 GrassCount = 60;

// 자리(x, y)의 Morton 부호다. 시험은 100 cm 격자에 놓는다.
uint32 MortonOf(const Vector3<float>& position) noexcept {
    uint32 code = 0;
    const uint32 x = static_cast<uint32>(position.x / 100.0f);
    const uint32 y = static_cast<uint32>(position.y / 100.0f);
    for (uint32 bit = 0; bit < 5; ++bit) {
        code |= ((x >> bit) & 1u) << (2 * bit);
        code |= ((y >> bit) & 1u) << (2 * bit + 1);
    }

    return code;
}

} // namespace

// 쿠킹한 식생은 편집 World가 보이는 것과 자리도 난수도 같고, 가까운 것끼리 모여 있다.
TEST(FoliageTools_CookedCellMatchesEdit) {
    CellCookScene scene("foliage-cook-cell");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.Plant(GrassId, GrassCount) &&
            scene.Plant(TreeId, 2));
    Array<FoliagePlacedInstance> shown(FoliageAllocator());
    REQUIRE(scene.world->With<FoliageCellComponent>(
        scene.node, [&shown](FoliageCellComponent& cell) noexcept {
            CHECK(cell.CollectInstances(0, PlantedCell, shown));
        }));
    const Array<FoliageCookedBlock> blocks = scene.Cook(2);
    REQUIRE(blocks.Size() == 2 && blocks[0].instances.Size() == GrassCount);
    CHECK(blocks[1].instances.Size() == 2 && scene.warnings.IsEmpty());
    bool isSame = true;
    bool isOrdered = true;
    for (usize index = 0; index < blocks[0].instances.Size(); ++index) {
        const FoliageCookedInstance& cooked = blocks[0].instances[index];
        // 시험은 z에 심은 차례를 적었다.
        const FoliagePlacedInstance& plant = shown[static_cast<usize>(cooked.position.z)];
        isSame = isSame && cooked.position == plant.position && cooked.variation == plant.variation;
        isOrdered = isOrdered && (index == 0 || MortonOf(blocks[0].instances[index - 1].position) <=
                                                    MortonOf(cooked.position));
    }

    CHECK(isSame && isOrdered);
}

// 전용 서버에는 충돌이 없는 식생이 없다. 번호는 칸의 타입 표와 맞는다. 남는 것이 없으면 행도 없다.
TEST(FoliageTools_ServerCookDropsFoliageWithoutCollision) {
    CellCookScene scene("foliage-cook-server");
    REQUIRE(scene.ready);
    CHECK(scene.Cook(0).IsEmpty());
    REQUIRE(scene.Plant(GrassId, 3));
    CHECK(scene.Cook(1).IsEmpty() && scene.warnings.IsEmpty());
    REQUIRE(scene.Plant(TreeId, 2));
    const Array<FoliageCookedBlock> server = scene.Cook(2);
    REQUIRE(server.Size() == 2);
    CHECK(server[0].instances.IsEmpty() && server[1].instances.Size() == 2);

    // "Custom"은 값이 정한다.
    REQUIRE(scene.EditType(TreeId, [](FoliageTypeStaticMesh& type) noexcept {
        CHECK(type.collisionProfileName.TryAssign("Custom"));
        type.bodySettings.collisionEnabled = CollisionEnabled::NoCollision;
    }));
    CHECK(scene.Cook(2).IsEmpty());

    // 충돌이 없어도 서버의 길찾기가 읽는다.
    REQUIRE(scene.EditType(TreeId, [](FoliageTypeStaticMesh& type) noexcept {
        type.navigationGeometryExport = NavigationGeometryExport::Always;
    }));
    CHECK(scene.Cook(2).Size() == 2);
    REQUIRE(scene.UseGraphics());
    CHECK(scene.Cook(2).Size() == 2);
}

// 프로젝트에 없는 타입의 식생은 빠지고 알린다. 다른 묶음은 그대로다. 놓지 않은 타입은 알리지
// 않는다.
TEST(FoliageTools_CookWarnsAboutMissingType) {
    CellCookScene scene("foliage-cook-missing");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.Plant(GoneId, 0) && scene.Plant(TreeId, 1));
    CHECK(scene.Cook(2).Size() == 2 && scene.warnings.IsEmpty());
    REQUIRE(scene.Plant(GoneId, 4));
    const Array<FoliageCookedBlock> blocks = scene.Cook(2);
    REQUIRE(blocks.Size() == 2);
    CHECK(blocks[0].instances.IsEmpty() && blocks[1].instances.Size() == 1);
    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].warning && scene.warnings[0].asset == FixedId(LevelId) &&
          scene.warnings[0].related == FixedId(GoneId) &&
          scene.warnings[0].code == AssetDiagnosticCode::MissingDependency);
}

// Actor를 놓는 타입의 식생은 레벨의 Actor로만 간다. 빠진다고 알리지 않는다.
TEST(FoliageTools_CookDropsActorPlants) {
    CellCookScene scene("foliage-cook-actor");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.AddActorType() && scene.Plant(BushId, 2));
    CHECK(scene.Cook(1).IsEmpty() && scene.warnings.IsEmpty());
    REQUIRE(scene.Plant(TreeId, 1));
    const Array<FoliageCookedBlock> blocks = scene.Cook(2);
    REQUIRE(blocks.Size() == 2);
    CHECK(blocks[0].instances.IsEmpty() && blocks[1].instances.Size() == 1);
    CHECK(scene.warnings.IsEmpty());
}

// 정적 메시만 그리는 Actor 타입은 정적 메시 타입처럼 인스턴스를 쓴다. 값을 바꾸면 키도 바뀐다.
TEST(FoliageTools_CookWritesInstancesOfStaticMeshOnlyActors) {
    CellCookScene scene("foliage-cook-pieces");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.AddActorType() && scene.Plant(BushId, 3));
    const ContentHash placed = scene.Key();
    CHECK(scene.Cook(1).IsEmpty());
    REQUIRE(scene.EditActorType(
        [](FoliageTypeActor& type, ObjectHandle) noexcept { type.staticMeshOnly = true; }));
    CHECK(scene.Key() != placed);
    const Array<FoliageCookedBlock> blocks = scene.Cook(1);
    REQUIRE(blocks.Size() == 1);
    CHECK(blocks[0].instances.Size() == 3 && scene.warnings.IsEmpty());
}

// 키는 놓은 타입의 수정과 칸의 번호를 따른다. 놓지 않은 타입의 수정은 따르지 않는다.
TEST(FoliageTools_CookKeyFollowsTypes) {
    CellCookScene scene("foliage-cook-key");
    REQUIRE(scene.ready && scene.Plant(GrassId, 1));
    const auto touch = [](FoliageTypeStaticMesh& type) noexcept { type.endCullDistance += 100; };
    const ContentHash base = scene.Key();
    CHECK(scene.Key() == base);
    REQUIRE(scene.EditType(TreeId, touch));
    CHECK(scene.Key() == base);
    REQUIRE(scene.EditType(GrassId, touch));
    const ContentHash edited = scene.Key();
    CHECK(edited != base);
    ObjectHandle owner;
    REQUIRE(scene.world->With<FoliageCellComponent>(
        scene.node, [&owner](FoliageCellComponent& cell) noexcept { owner = cell.GetOwner(); }));
    REQUIRE(scene.world->With<FoliageCellActor>(
        owner, [](FoliageCellActor& cell) noexcept { cell.cell = IntVec2(0, 0); }));
    CHECK(scene.Key() != edited);

    // 구워 넣는 레벨의 키도 그 레벨이 쓰는 타입을 따른다.
    REQUIRE(scene.SaveLevelPackage());
    const auto embeddedKey = [&scene]() noexcept {
        NuggetKeyWriter writer;
        auto level = scene.project.index.FindById(FixedId(LevelId));
        CHECK(level &&
              scene.cooker.WriteEmbeddedLevelKey(writer, *level.Value(), scene.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash embedded = embeddedKey();
    REQUIRE(scene.EditType(TreeId, touch));
    CHECK(embeddedKey() == embedded);
    REQUIRE(scene.EditType(GrassId, touch));
    CHECK(embeddedKey() != embedded);
}

// 레벨 쿠킹의 끝단이다. 쿠킹 패키지의 칸에는 게임이 읽는 행 하나만 있고, 그 식생은 칸의 번호로 정한
// 수를 갖는다.
TEST(FoliageTools_LevelCarriesCookedCell) {
    CellCookScene scene("foliage-cook-level");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.Plant(TreeId, 5));
    Array<FoliagePlacedInstance> shown(FoliageAllocator());
    REQUIRE(scene.world->With<FoliageCellComponent>(
        scene.node, [&shown](FoliageCellComponent& cell) noexcept {
            CHECK(cell.CollectInstances(0, PlantedCell, shown));
        }));
    REQUIRE(scene.SaveLevelPackage());
    MemoryPackageSink sink(scene.env.allocator);
    REQUIRE(scene.CookLevel(sink));
    CHECK(scene.warnings.IsEmpty());

    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 1);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr && cooked->componentData.Size() == 1u);
    const LevelComponentData& cell = cooked->componentData[0];
    CHECK(cell.type == GeneratedType<FoliageCellComponent>::Id());
    Array<uint8> bytes(scene.env.allocator);
    bool inPackage = false;
    REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, sink.Bytes(), {}, cell.data, cell.codec,
                            cell.rawBytes, bytes, inPackage));
    auto read = FoliageCookedCellData::TryRead(bytes.View(), 1);
    REQUIRE(read && read.Value()[0].instances.Size() == 5);
    for (const FoliageCookedInstance& plant : read.Value()[0].instances) {
        CHECK(plant.variation == shown[static_cast<usize>(plant.position.z)].variation);
    }
}

// 메시가 없는 타입은 크기를 모른다. 오류는 아니다.
TEST(FoliageTools_TypeWithoutMeshHasNoBounds) {
    CellCookScene scene("foliage-type-bounds");
    REQUIRE(scene.ready);
    AssetBoundsReader reader(scene.env.allocator);
    ComponentBounds bounds;
    CHECK(!reader.Find(FixedId(TreeId), bounds));
    REQUIRE(reader.Read(*scene.set, &scene.hooks));
    CHECK(!reader.Find(FixedId(TreeId), bounds));
    const AssetBoundsReader::Missing missing = reader.FindMissing();
    CHECK(missing.count == 1 && missing.first == FixedId(TreeId) &&
          missing.error == ErrorCode::NotFound);
}

} // namespace rocks::test::foliage_cell_cook_tests_file

#endif
