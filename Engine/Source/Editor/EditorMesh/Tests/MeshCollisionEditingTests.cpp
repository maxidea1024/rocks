#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshCollisionTestSupport.h"

#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>

// 정적 메시 충돌 편집 시험이다(Docs/Design/MeshEditor 16.4절 1·6–10): 고른 것과 보기, 명령마다의
// 값·고른 것·실행 취소, 읽기 전용, 다른 메시에서 복사.
namespace mesh_collision_editing_tests_file {

using namespace rocks;
using namespace mesh_collision_test;
using editor::CollisionViewState;

namespace {

constexpr uint64 CrateId = 7311;
constexpr uint64 SteelId = 7312;
constexpr uint64 MissingId = 7398;
constexpr double PlaceTolerance = 1.0e-4;

constexpr CollisionShapeRef SphereRef(uint32 index) noexcept {
    return {.kind = SimpleCollisionShapeKind::Sphere, .index = index};
}

constexpr CollisionShapeRef BoxRef(uint32 index) noexcept {
    return {.kind = SimpleCollisionShapeKind::Box, .index = index};
}

constexpr CollisionShapeRef ConvexRef(uint32 index) noexcept {
    return {.kind = SimpleCollisionShapeKind::Convex, .index = index};
}

bool IsNear(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() < PlaceTolerance;
}

// 장면에 새 정적 메시를 만들고 fn(값)으로 채운다.
template <class Fn>
ObjectHandle MakeCrate(Scene& scene, Fn&& fn) noexcept {
    if (!scene.Create("/Game/Crate", ObjectTypeIdOf<StaticMesh>(), CrateId)) {
        return {};
    }

    const ObjectHandle crate = RepresentativeOf(scene.assets.session.Packages(), CrateId);
    auto borrowed = scene.Registry().ResolveForWrite<StaticMesh>(scene.Access(), crate);
    if (!borrowed) {
        return {};
    }

    auto value = borrowed.Value().Get();
    return value && fn(*value.Value()) ? crate : ObjectHandle{};
}

} // namespace

// 고르면 보기가 켜지고, 보기를 끄면 고른 것이 비워진다. 바뀔 때만 알린다.
TEST(CollisionViewState_SelectionAndShow) {
    SystemAllocator allocator;
    CollisionViewState state(allocator);
    uint32 changes = 0;
    state.SetOnChanged(Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; }));
    CHECK(!state.IsShown() && state.Selected().IsEmpty());

    REQUIRE(state.Add(BoxRef(0)));
    REQUIRE(state.Add(SphereRef(1)));
    CHECK(state.IsShown() && state.Selected().Size() == 2u && changes == 2u);
    // 이미 고른 것은 마지막으로 옮긴다.
    REQUIRE(state.Add(BoxRef(0)));
    CHECK(state.Selected().Size() == 2u && state.Selected()[1] == BoxRef(0));
    CHECK(state.IsSelected(SphereRef(1)) && !state.IsSelected(SphereRef(0)));
    changes = 0;
    state.Remove(SphereRef(0));
    CHECK(state.Selected().Size() == 2u && changes == 0u);
    state.Remove(SphereRef(1));
    CHECK(state.Selected().Size() == 1u && changes == 1u);

    state.SetShown(false);
    CHECK(!state.IsShown() && state.Selected().IsEmpty() && changes == 2u);
    state.SetShown(false);
    state.Clear();
    CHECK(changes == 2u);

    // 없는 형상만 빠진다.
    SimpleCollision collision(allocator);
    REQUIRE(collision.boxes.TryPushBack(CollisionBox{}));
    REQUIRE(state.Add(BoxRef(1)));
    REQUIRE(state.Add(BoxRef(0)));
    state.KeepExisting(collision);
    CHECK(state.Selected().Size() == 1u && state.Selected()[0] == BoxRef(0) && state.IsShown());
}

// 상자·구·캡슐은 LOD 0에 맞고, 같은 자리의 형상이 있으면 (10, 10, 10)씩 밀린다. 더하기와 밀기는
// 기록 하나다.
TEST(MeshCollisionEditing_AddShapes) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    CHECK(editing.CanEdit() && !editing.HasShapes() && !editing.HasBoxes());

    const CollisionShapeRef first[] = {BoxRef(0)};
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    CHECK(bench.Recorded("Create Box Collision") && bench.Counts(0, 1, 0, 0));
    CHECK(bench.Selected(first) && editing.State().IsShown());
    CHECK(editing.HasShapes() && editing.HasBoxes());
    // 두 상자를 덮는다: X 0–300, Y 0–60, Z 0–40.
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        const CollisionBox& box = mesh.simpleCollision.boxes[0];
        return IsNear(box.center, Vec3d(150.0, 30.0, 20.0)) &&
               IsNear(box.size, Vec3d(300.0, 60.0, 40.0));
    }));

    const CollisionShapeRef second[] = {BoxRef(1)};
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    CHECK(bench.Recorded("Create Box Collision") && bench.Selected(second));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    CHECK(bench.Recorded("Create Box Collision") && bench.Counts(0, 3, 0, 0));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return IsNear(mesh.simpleCollision.boxes[1].center, Vec3d(160.0, 40.0, 30.0)) &&
               IsNear(mesh.simpleCollision.boxes[2].center, Vec3d(170.0, 50.0, 40.0));
    }));

    // 되돌리면 형상과 함께 고른 것도 없어진다.
    REQUIRE(bench.Undo());
    CHECK(bench.Counts(0, 2, 0, 0) && bench.Selected({}));

    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Sphere));
    CHECK(bench.Recorded("Create Sphere Collision"));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Capsule));
    CHECK(bench.Recorded("Create Capsule Collision") && bench.Counts(1, 2, 1, 0));
    CHECK(editing.AddShape(SimpleCollisionShapeKind::Convex).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Unchanged() && bench.window.notices == 0u);
}

// k-DOP은 convex이고 밀리지 않는다.
TEST(MeshCollisionEditing_AddKDop) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    uint32 count = 0;
    for (const CollisionKDop directions :
         {CollisionKDop::TenX, CollisionKDop::TenY, CollisionKDop::TenZ, CollisionKDop::Eighteen,
          CollisionKDop::TwentySix, CollisionKDop::TwentySix}) {
        REQUIRE(editing.AddKDop(directions));
        const CollisionShapeRef added[] = {ConvexRef(count)};
        CHECK(bench.Recorded("Create Convex Collision") && bench.Selected(added));
        ++count;
        CHECK(bench.Counts(0, 0, 0, count));
    }

    CHECK(!editing.HasBoxes() && editing.HasShapes());
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        for (const CollisionConvex& convex : mesh.simpleCollision.convexes) {
            if (convex.vertices.IsEmpty() || convex.indices.IsEmpty() ||
                !IsNear(convex.transform.translation, Vec3d())) {
                return false;
            }
        }

        return true;
    }));
}

// 원본이 없는 메시에서는 만들 것이 없음을 알리고 그대로다.
TEST(MeshCollisionEditing_NoGeometry) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    const StringView fields[] = {"sourceLods"};
    REQUIRE(
        bench.scene.EditBox(fields, [](StaticMesh& mesh) noexcept { mesh.sourceLods.Clear(); }));
    bench.MarkRecords();
    CHECK(bench.editing.AddShape(SimpleCollisionShapeKind::Box).Error() == ErrorCode::NotFound);
    CHECK(bench.window.notices == 1u && bench.window.notice.View() == "Could not create geometry.");
    CHECK(bench.editing.AddKDop(CollisionKDop::TenX).Error() == ErrorCode::NotFound);
    CHECK(bench.window.notices == 2u && bench.Unchanged() && bench.Counts(0, 0, 0, 0));
}

// 상자는 모두 convex가 되고 새 convex가 골라진다. 한 번에 되돌아온다.
TEST(MeshCollisionEditing_ConvertBoxes) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    REQUIRE(editing.ConvertBoxes());
    CHECK(bench.Unchanged());

    REQUIRE(editing.AddKDop(CollisionKDop::TenX));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Sphere));
    bench.MarkRecords();
    REQUIRE(editing.ConvertBoxes());
    const CollisionShapeRef made[] = {ConvexRef(1), ConvexRef(2)};
    CHECK(bench.Recorded("Convert Boxes to Convex") && bench.Counts(1, 0, 0, 3));
    CHECK(bench.Selected(made) && !editing.HasBoxes());
    REQUIRE(bench.Undo());
    CHECK(bench.Counts(1, 2, 0, 1) && bench.Selected({}));
}

TEST(MeshCollisionEditing_RemoveDeleteDuplicate) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Sphere));
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    bench.MarkRecords();

    // 복제는 새 형상을 고른다.
    const CollisionShapeRef both[] = {SphereRef(0), BoxRef(0)};
    REQUIRE(bench.Select(both));
    REQUIRE(editing.DuplicateSelected());
    const CollisionShapeRef copies[] = {SphereRef(1), BoxRef(2)};
    CHECK(bench.Recorded("Duplicate Collision") && bench.Counts(2, 3, 0, 0));
    CHECK(bench.Selected(copies));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        const SimpleCollision& shapes = mesh.simpleCollision;
        const Vec3d step(20.0, 20.0, 20.0);
        return IsNear(shapes.spheres[1].center, shapes.spheres[0].center + step) &&
               IsNear(shapes.boxes[2].center, shapes.boxes[0].center + step);
    }));

    // 고른 것만 지우고 고른 것을 비운다.
    const CollisionShapeRef firstBox[] = {BoxRef(0)};
    REQUIRE(bench.Select(firstBox));
    REQUIRE(editing.DeleteSelected());
    CHECK(bench.Recorded("Delete Collision") && bench.Counts(2, 2, 0, 0) && bench.Selected({}));
    // 고른 것이 없으면 기록하지 않는다.
    REQUIRE(editing.DeleteSelected());
    REQUIRE(editing.DuplicateSelected());
    CHECK(bench.Unchanged() && bench.Counts(2, 2, 0, 0));

    REQUIRE(bench.Select(firstBox));
    REQUIRE(editing.RemoveAll());
    CHECK(bench.Recorded("Remove Collision") && bench.Counts(0, 0, 0, 0) && bench.Selected({}));
    REQUIRE(editing.RemoveAll());
    CHECK(bench.Unchanged());
    REQUIRE(bench.Undo());
    CHECK(bench.Counts(2, 2, 0, 0));
}

// 글로 복사한 형상은 convex의 점까지 다시 붙는다. 고른 것은 그대로다.
TEST(MeshCollisionEditing_CopyPaste) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    REQUIRE(editing.AddKDop(CollisionKDop::Eighteen));
    bench.MarkRecords();
    const CollisionShapeRef both[] = {BoxRef(0), ConvexRef(0)};
    REQUIRE(bench.Select(both));
    String text(bench.scene.allocator);
    REQUIRE(editing.WriteSelected(text));
    CHECK(IsCollisionText(text.View()) && bench.Unchanged());

    REQUIRE(editing.Paste(text.View()));
    CHECK(bench.Recorded("Paste Collision") && bench.Counts(0, 2, 0, 2) && bench.Selected(both));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        const SimpleCollision& shapes = mesh.simpleCollision;
        return IsNear(shapes.boxes[1].center, shapes.boxes[0].center) &&
               shapes.convexes[1].vertices.SameContent(shapes.convexes[0].vertices);
    }));

    // 고른 것이 없으면 보기를 켠다.
    editing.State().SetShown(false);
    REQUIRE(editing.Paste(text.View()));
    CHECK(editing.State().IsShown() && bench.Selected({}));
    bench.MarkRecords();
    CHECK(!editing.Paste("{\"rocksCollision\":1") && bench.Unchanged());
    CHECK(bench.window.notices == 1u &&
          bench.window.notice.View() == "The collision could not be changed.");
}

// 다른 메시의 단순 충돌과 몸체 값을 한 번에 가져온다.
TEST(MeshCollisionEditing_CopyFromMesh) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.scene;
    REQUIRE(scene.Create("/Game/Steel", ObjectTypeIdOf<PhysicalMaterial>(), SteelId));
    const ObjectHandle steel = RepresentativeOf(scene.assets.session.Packages(), SteelId);
    ObjectHandle crate = MakeCrate(scene, [](StaticMesh& mesh) noexcept {
        CollisionBox box;
        box.center = Vec3d(1.0, 2.0, 3.0);
        box.size = Vec3d(40.0, 50.0, 60.0);
        mesh.complexity = CollisionComplexity::SimpleAsComplex;
        mesh.doubleSidedGeometry = true;
        mesh.defaultCollision.objectType = CollisionChannel::WorldDynamic;
        return mesh.simpleCollision.boxes.TryPushBack(box).IsOk() &&
               mesh.simpleCollision.spheres.TryPushBack(CollisionSphere{}).IsOk();
    });
    REQUIRE(!crate.IsNull() && !steel.IsNull());
    {
        auto borrowed = scene.Registry().ResolveForWrite<StaticMesh>(scene.Access(), crate);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        REQUIRE(scene.Registry().SetReference(scene.Access(), crate,
                                              value.Value()->physicalMaterial, steel));
    }

    // 원본의 상자를 convex로 바꿔 점이 있는 형상도 옮기는지 본다.
    auto document = scene.editing->OpenDocument(FixedId(CrateId));
    REQUIRE(document);
    MeshCollisionEditing other(scene.allocator);
    REQUIRE(other.Start({.document = document.Value(),
                         .commands = &scene.commands,
                         .mesh = crate,
                         .assets = &scene.assets.session}));
    REQUIRE(other.ConvertBoxes());
    other.Release();

    REQUIRE(bench.editing.AddShape(SimpleCollisionShapeKind::Capsule));
    bench.MarkRecords();
    REQUIRE(bench.editing.CopyFrom(FixedId(CrateId)));
    CHECK(bench.Recorded("Copy Collision from Selected Static Mesh"));
    CHECK(bench.Counts(1, 0, 0, 1) && bench.Selected({}));
    const auto copied = [steel](const StaticMesh& mesh) noexcept {
        return mesh.complexity == CollisionComplexity::SimpleAsComplex &&
               mesh.doubleSidedGeometry &&
               mesh.defaultCollision.objectType == CollisionChannel::WorldDynamic &&
               mesh.physicalMaterial.Handle() == steel &&
               !mesh.simpleCollision.convexes[0].vertices.IsEmpty();
    };
    CHECK(scene.ReadBox(copied));
    // 가져온 convex의 점은 이 메시의 패키지에 있다.
    const CollisionShapeRef convex[] = {ConvexRef(0)};
    REQUIRE(bench.Select(convex));
    String text(scene.allocator);
    CHECK(bench.editing.WriteSelected(text));

    REQUIRE(bench.Undo());
    CHECK(bench.Counts(0, 0, 1, 0));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.complexity == CollisionComplexity::Default && !mesh.doubleSidedGeometry &&
               mesh.defaultCollision.objectType == CollisionChannel::WorldStatic &&
               mesh.physicalMaterial.Handle().IsNull();
    }));

    // 이 메시 자신, 없는 에셋, 정적 메시가 아닌 에셋이다.
    CHECK(bench.editing.CopyFrom(FixedId(BoxId)).Error() == ErrorCode::InvalidArgument);
    CHECK(!bench.editing.CopyFrom(FixedId(MissingId)));
    CHECK(!bench.editing.CopyFrom(FixedId(BodyId)));
    CHECK(bench.Unchanged() && bench.Counts(0, 0, 1, 0) && bench.window.notices == 2u);
}

// 읽기 전용 문서에서는 아무것도 바뀌지 않고, 고른 것을 복사하는 것만 된다.
TEST(MeshCollisionEditing_ReadOnly) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    const CollisionShapeRef box[] = {BoxRef(0)};
    String text(bench.scene.allocator);
    REQUIRE(editing.WriteSelected(text));
    bench.MarkRecords();
    const usize bulks = mesh_import_flow_test::BulkCountOf(bench.scene, BoxId);
    bench.scene.boxDoc->SetReadOnly(true);
    CHECK(!editing.CanEdit() && editing.HasShapes());
    CHECK(!editing.AddShape(SimpleCollisionShapeKind::Box) &&
          !editing.AddKDop(CollisionKDop::TenX) && !editing.ConvertBoxes() &&
          !editing.RemoveAll() && !editing.DeleteSelected() && !editing.DuplicateSelected() &&
          !editing.Paste(text.View()));
    CHECK(bench.Counts(0, 1, 0, 0) && bench.Selected(box) && bench.window.notices == 7u);
    // 넣지 못한 convex의 bulk는 패키지에 남지 않는다.
    CHECK(mesh_import_flow_test::BulkCountOf(bench.scene, BoxId) == bulks);
    CHECK(editing.WriteSelected(text));
    bench.scene.boxDoc->SetReadOnly(false);
    CHECK(bench.Unchanged());

    editing.Release();
    CHECK(!editing.CanEdit() && !editing.HasShapes());
    CHECK(editing.Paste(text.View()).Error() == ErrorCode::NotReady &&
          editing.CopyFrom(FixedId(CrateId)).Error() == ErrorCode::NotReady &&
          editing.WriteSelected(text).Error() == ErrorCode::NotReady);
}

// 나누기의 재료는 충돌을 켠 섹션의 삼각형이고, 결과는 있던 형상을 모두 바꾼다.
TEST(MeshCollisionEditing_DecompositionTriangles) {
    CollisionBench bench;
    REQUIRE(bench.ready);
    MeshCollisionEditing& editing = bench.editing;
    MeshCollisionEditing::CollisionTriangles triangles(bench.scene.allocator);
    REQUIRE(editing.ReadTriangles(triangles));
    CHECK(triangles.indices.Size() == 72u && triangles.positions.Size() == 16u);
    REQUIRE(PutBoxes(bench.scene, false));
    REQUIRE(editing.ReadTriangles(triangles));
    CHECK(triangles.indices.Size() == 36u);
    bool first = true;
    for (const uint32 index : triangles.indices) {
        first = first && triangles.positions[index].x <= 100.0f;
    }

    CHECK(first);

    REQUIRE(editing.AddShape(SimpleCollisionShapeKind::Box));
    bench.MarkRecords();
    Array<ConvexGeometry> hulls(bench.scene.allocator);
    ConvexGeometry geometry(bench.scene.allocator);
    CollisionConvex convex;
    CollisionBox box;
    box.size = Vec3d(10.0, 10.0, 10.0);
    REQUIRE(MakeBoxConvex(box, geometry, convex));
    REQUIRE(hulls.TryPushBack(Move(geometry)));
    REQUIRE(editing.ReplaceWithHulls(Move(hulls)));
    CHECK(bench.Recorded("Create Convex Collision") && bench.Counts(0, 0, 0, 1));
    CHECK(bench.Selected({}));
    REQUIRE(bench.Undo());
    CHECK(bench.Counts(0, 1, 0, 0));
}

} // namespace mesh_collision_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
