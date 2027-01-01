// 저장한 칸의 크기와 스트리밍 셀, 플러그인이 올리는 쿠커와 크기 hook의 시험이다(Docs/Design/Foliage
// 8.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Runtime/MeshSource/Tests/MeshSourceTestSupport.h"
#include "FoliageCellCookTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Base/InitializerList.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/FoliageType.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ProductCookProcessors/PluginCookProcessors.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::test::foliage_cell_streaming_tests_file {

namespace {

using namespace foliage_cell_cook;

constexpr uint64 MeshId = 5670;
// 메시는 XY 100 × 100 사각형이다(BuildQuad).
constexpr double QuadSide = 100.0;
constexpr IntVec2 NextCell{3, -3};

// bulk 하나를 열린 패키지 id의 저장소로 옮긴다.
bool MoveBulk(EditorPackageSet& set, uint64 id, MemoryBulkSource& from, BulkDataRef& ref) noexcept {
    auto bytes = from.ReadBulk(ref);
    Array<uint8> copy(FoliageAllocator());
    if (!bytes || !copy.TryAppend(bytes.Value())) {
        return false;
    }

    auto staged = set.StageBulk(FixedId(id), Move(copy));
    if (staged) {
        ref = staged.Value();
    }

    return staged.IsOk();
}

// 사각형 메시(MeshId)를 만들어 저장한다.
bool AddQuadMesh(CellCookScene& scene) noexcept {
    EditorPackageSet& set = *scene.set;
    ObjectRegistry& registry = set.Registry();
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Foliage/Trunk");
    if (!path || !set.Create(path.Value(), GeneratedType<StaticMesh>::Id(), FixedId(MeshId))) {
        return false;
    }

    MeshSource quad(scene.env.allocator);
    MemoryBulkSource bulk(scene.env.allocator);
    StaticMeshSourceLod lod(scene.env.allocator);
    lod.hasSource = true;
    if (!mesh_source_test::BuildQuad(quad) || !quad.Store(bulk, scene.env.names, lod.source) ||
        !MoveBulk(set, MeshId, bulk, lod.source.topology)) {
        return false;
    }

    for (MeshAttributeRecord& record : lod.source.attributes) {
        if (!MoveBulk(set, MeshId, bulk, record.data)) {
            return false;
        }
    }

    const ObjectHandle mesh = RepresentativeOf(set, MeshId);
    return WithBorrow<StaticMesh>(registry, mesh,
                                  [&lod](StaticMesh& value) noexcept {
                                      return value.sourceLods.TryPushBack(Move(lod)).IsOk();
                                  }) &&
           set.MarkDirty(FixedId(MeshId)) &&
           set.Save(FixedId(MeshId), scene.lock, EditorSaveOptions{});
}

// 나무 타입의 메시로 사각형을 단다.
bool GiveTreeAMesh(CellCookScene& scene) noexcept {
    EditorPackageSet& set = *scene.set;
    return AddQuadMesh(scene) && scene.EditType(TreeId, [&](FoliageTypeStaticMesh& type) noexcept {
        CHECK(set.Registry().SetReference(set.Access(), RepresentativeOf(set, TreeId), type.mesh,
                                          RepresentativeOf(set, MeshId)));
    });
}

// 정적 메시만 그리는 Actor 타입에 사각형 둘을 단다. 둘째는 +x로 offset만큼 떨어져 있다.
bool GiveBushPieces(CellCookScene& scene, double offset) noexcept {
    EditorPackageSet& set = *scene.set;
    return AddQuadMesh(scene) && scene.AddActorType() &&
           scene.EditActorType([&](FoliageTypeActor& type, ObjectHandle bush) noexcept {
               type.staticMeshOnly = true;
               ObjectRegistry& registry = set.Registry();
               REQUIRE(registry.AddElement(set.Access(), bush, type.pieces));
               FoliageActorPiece& piece = type.pieces[0];
               CHECK(registry.SetElementReference(set.Access(), bush, type.pieces, 0, piece.mesh,
                                                  RepresentativeOf(set, MeshId)));
               CHECK(piece.transforms.TryPushBack(Transform{}) &&
                     piece.transforms.TryPushBack(
                         Transform(Quatd::Identity(), Vec3d(offset, 0.0, 0.0), Vec3d::One())));
           });
}

// 저장된 레벨에서 칸 Actor의 행이다. boundsMin.x 순으로 둘까지 담고 수를 돌려준다.
usize CellRows(CellCookScene& scene, const StreamingActorDescriptor* (&rows)[2]) noexcept {
    const LevelAsset* asset =
        Pointer<LevelAsset>(scene.set->Registry(), RepresentativeOf(*scene.set, LevelId));
    usize count = 0;
    if (asset != nullptr) {
        for (const StreamingActorDescriptor& row : asset->streamingDescriptors) {
            if (row.type != ObjectTypeIdOf<FoliageCellActor>()) {
                continue;
            }

            if (count < 2) {
                rows[count] = &row;
            }

            ++count;
        }
    }

    if (count == 2 && rows[1]->boundsMin.x < rows[0]->boundsMin.x) {
        const StreamingActorDescriptor* first = rows[1];
        rows[1] = rows[0];
        rows[0] = first;
    }

    return count;
}

// 나무 둘을 심은 칸의 상자인지다. 자리는 칸 가운데에서 (0, 0, 0)과 (3100, 0, 1)이고, extraX는
// 메시가 +x로 커진 길이다.
bool IsPlantedBox(const StreamingActorDescriptor& row, IntVec2 cell, double extraX) noexcept {
    constexpr double Tolerance = 0.01;
    const Vec3d center = FoliageCellGrid::Center(cell, FoliageSettings::DefaultGridSize);
    return (row.boundsMin - center).Length() <= Tolerance &&
           (row.boundsMax - center - Vec3d(3100.0 + QuadSide + extraX, QuadSide, 1.0)).Length() <=
               Tolerance;
}

} // namespace

// 저장하는 레벨은 칸마다 식생의 메시까지 든 크기를 적는다. 메시를 키우고 다시 저장하면 따른다.
TEST(FoliageTools_SavedCellSizeFollowsTheMesh) {
    CellCookScene scene("foliage-cell-size");
    REQUIRE(scene.ready && GiveTreeAMesh(scene) && scene.Plant(TreeId, 2) &&
            scene.SaveLevelPackage());
    const StreamingActorDescriptor* rows[2] = {};
    REQUIRE(CellRows(scene, rows) == 1);
    CHECK(rows[0]->spatiallyLoaded && IsPlantedBox(*rows[0], PlantedCell, 0.0));

    constexpr double Grown = 50.0;
    REQUIRE(scene.set->Open(FixedId(MeshId)));
    REQUIRE(WithBorrow<StaticMesh>(scene.set->Registry(), RepresentativeOf(*scene.set, MeshId),
                                   [](StaticMesh& mesh) noexcept {
                                       mesh.positiveBoundsExtension = Vec3d(Grown, 0.0, 0.0);
                                       return true;
                                   }));
    REQUIRE(scene.set->MarkDirty(FixedId(MeshId)) &&
            scene.set->Save(FixedId(MeshId), scene.lock, EditorSaveOptions{}));
    REQUIRE(CellRows(scene, rows) == 1);
    CHECK(IsPlantedBox(*rows[0], PlantedCell, 0.0));
    REQUIRE(scene.SaveLevelPackage() && CellRows(scene, rows) == 1);
    CHECK(IsPlantedBox(*rows[0], PlantedCell, Grown));
}

// 메시가 여럿인 식생이면 메시를 모두 감싸는 크기다.
TEST(FoliageTools_SavedCellSizeCoversEveryPiece) {
    constexpr double Offset = 250.0;
    CellCookScene scene("foliage-cell-pieces");
    REQUIRE(scene.ready && GiveBushPieces(scene, Offset) && scene.Plant(BushId, 2) &&
            scene.SaveLevelPackage());
    const StreamingActorDescriptor* rows[2] = {};
    REQUIRE(CellRows(scene, rows) == 1);
    CHECK(IsPlantedBox(*rows[0], PlantedCell, Offset));
}

// 칸의 크기와 스트리밍 셀의 크기가 같으면 칸마다 셀 하나에 들고, 그 셀이 제 식생의 행을 갖는다.
TEST(FoliageTools_StreamingCellsCarryOneFoliageCellEach) {
    CellCookScene scene("foliage-cell-streaming");
    REQUIRE(scene.ready && scene.UseGraphics() && GiveTreeAMesh(scene));
    const ObjectHandle next = scene.AddCell(NextCell);
    REQUIRE(!next.IsNull() && scene.Plant(TreeId, 2) && scene.PlantIn(next, TreeId, 3));
    REQUIRE(scene.world->With<WorldSettings>(
        scene.world->LevelWorldSettings(scene.levelHandle),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; }));
    REQUIRE(scene.SaveLevelPackage());
    MemoryPackageSink sink(scene.env.allocator);
    REQUIRE(scene.CookLevel(sink));

    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 1);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr && cooked->componentData.IsEmpty() &&
            cooked->streamingCells.Size() == 2);
    bool hasCell[2] = {};
    for (usize index = 0; index < cooked->streamingCells.Size(); ++index) {
        StreamingCellRecord cell(scene.env.allocator);
        REQUIRE(ReadStreamingCell(cooked->streamingCells, index, cell));
        REQUIRE(cell.spatial && cell.actorCount == 1 && cell.componentData.Size() == 1);
        CHECK(cell.hierarchyLevel == 0 && cell.y == PlantedCell.y);
        CHECK(cell.x == PlantedCell.x || cell.x == NextCell.x);
        const bool isNext = cell.x == NextCell.x;
        CHECK(!hasCell[isNext ? 1 : 0]);
        hasCell[isNext ? 1 : 0] = true;
        const LevelComponentData& row = cell.componentData[0];
        Array<uint8> bytes(scene.env.allocator);
        bool inPackage = false;
        REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, sink.Bytes(), {}, row.data, row.codec,
                                row.rawBytes, bytes, inPackage));
        auto read = FoliageCookedCellData::TryRead(bytes.View(), 1);
        REQUIRE(read);
        CHECK(read.Value()[0].instances.Size() == (isNext ? 3u : 2u));
    }

    CHECK(hasCell[0] && hasCell[1]);
}

// 켜진 플러그인은 제품 쿠킹에 식생 타입의 처리기와 칸의 쿠커를, hook 표에 타입의 크기를 올린다.
TEST(FoliageTools_PluginRegistersCookersAndBounds) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterWorldTypes(env.modules) && RegisterMeshTypes(env.modules) &&
            RegisterMaterialTypes(env.modules) && RegisterFoliageTypes(env.modules));
    ModuleLoader& modules = test::ProcessModules();
    REQUIRE(modules.Load("FoliageTools").IsOk());
    ProductCookProcessors product(env.allocator, nullptr);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(RegisterPluginCookProcessors(modules, product, table));
    auto processor = table.Find(GeneratedType<FoliageTypeStaticMesh>::Id());
    CHECK(processor && processor.Value() != &fallback);
    // 칸의 쿠커가 이미 있다.
    const FoliageCellDataCooker another;
    CHECK(product.level.AddComponentDataCooker(GeneratedType<FoliageCellComponent>::Id(), another)
              .Error() == ErrorCode::AlreadyExists);

    AssetTypeHookTable hooks(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterPluginTypeHooks(modules, hooks, tokens));
    for (const TypeId type :
         {GeneratedType<FoliageTypeStaticMesh>::Id(), GeneratedType<FoliageTypeActor>::Id()}) {
        CHECK(hooks.FindExtension(type, AssetBoundsExtension) != nullptr);
    }
}

} // namespace rocks::test::foliage_cell_streaming_tests_file

#endif
