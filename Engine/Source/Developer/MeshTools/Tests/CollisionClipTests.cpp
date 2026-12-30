#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <MeshTools/Collision/CollisionClip.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시 사이로 옮기는 충돌 형상과 클립보드 글 시험이다(Docs/Design/MeshEditor 16.4절 2·9).
using namespace rocks;
namespace collision_clip_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

constexpr uint64 MaxAllocations = 400;

// 이진수로 딱 떨어지지 않는 값과 큰 좌표를 일부러 쓴다(글을 거쳐도 그대로여야 한다).
constexpr float OddRadius = 12.3456789f;
constexpr double OddCoordinate = 1.0 / 3.0;
constexpr double FarCoordinate = 123456789.0123;

struct NameScene {
    NameScene() noexcept : names(allocator) {
        ready = names.Initialize().IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
};

// 사면체다. scale로 서로 다른 점을 만든다.
bool MakeTetrahedron(double scale, ConvexGeometry& out) noexcept {
    for (const Vec3d& vertex : {Vec3d(0.0, 0.0, 0.0), Vec3d(scale, 0.0, 0.0),
                                Vec3d(0.0, scale, 0.0), Vec3d(OddCoordinate, 0.0, scale)}) {
        if (!out.vertices.TryPushBack(vertex)) {
            return false;
        }
    }

    for (const uint32 index : {0u, 1u, 2u, 0u, 3u, 1u, 0u, 2u, 3u, 1u, 3u, 2u}) {
        if (!out.indices.TryPushBack(index)) {
            return false;
        }
    }

    return true;
}

// 종류마다 하나씩(볼록은 둘 — 하나는 index가 없다) 담은 clip이다. 값은 모두 기본값과 다르다.
bool MakeClip(CollisionClip& out, Name name) noexcept {
    CollisionSphere sphere;
    sphere.name = name;
    sphere.contributeToMass = false;
    sphere.collisionEnabled = CollisionEnabled::QueryOnly;
    sphere.restOffset = -0.1f;
    sphere.center = Vec3d(OddCoordinate, -FarCoordinate, 3.0);
    sphere.radius = OddRadius;
    CollisionBox box;
    box.center = Vec3d(1.0, 2.0, 3.0);
    box.rotation = Rotator<double>(10.1, -20.2, 30.3);
    box.size = Vec3d(OddCoordinate, 5.0, 6.0);
    CollisionCapsule capsule;
    capsule.rotation = Rotator<double>(0.0, 90.0, 0.0);
    capsule.radius = OddRadius;
    capsule.length = 7.7f;
    CollisionTaperedCapsule tapered;
    tapered.radius0 = 3.3f;
    tapered.radius1 = 4.4f;
    tapered.length = 5.5f;
    CollisionCylinder cylinder;
    cylinder.radius = 8.8f;
    cylinder.length = 9.9f;
    CollisionConvex convex;
    convex.transform.translation = Vec3d(-1.0, OddCoordinate, 2.0);
    convex.transform.rotation = Rotator<double>(15.0, 25.0, 35.0).ToQuaternion();
    convex.transform.scale = Vec3d(1.0, 2.0, 0.5);
    ConvexGeometry first(out.convexes.GetAllocator());
    ConvexGeometry second(out.convexes.GetAllocator());
    if (!MakeTetrahedron(10.0, first) || !MakeTetrahedron(FarCoordinate, second)) {
        return false;
    }

    second.indices.Clear();
    return out.shapes.spheres.TryPushBack(sphere) && out.shapes.boxes.TryPushBack(box) &&
           out.shapes.capsules.TryPushBack(capsule) &&
           out.shapes.taperedCapsules.TryPushBack(tapered) &&
           out.shapes.cylinders.TryPushBack(cylinder) && out.shapes.convexes.TryPushBack(convex) &&
           out.shapes.convexes.TryPushBack(CollisionConvex{}) &&
           out.convexes.TryPushBack(Move(first)) && out.convexes.TryPushBack(Move(second));
}

bool SameGeometry(const ConvexGeometry& a, const ConvexGeometry& b) noexcept {
    bool same = a.vertices.Size() == b.vertices.Size() && a.indices.Size() == b.indices.Size();
    for (usize index = 0; same && index < a.vertices.Size(); ++index) {
        same = a.vertices[index] == b.vertices[index];
    }

    for (usize index = 0; same && index < a.indices.Size(); ++index) {
        same = a.indices[index] == b.indices[index];
    }

    return same;
}

template <typename Shape>
bool SameCommon(const Shape& a, const Shape& b) noexcept {
    return a.name == b.name && a.contributeToMass == b.contributeToMass &&
           a.collisionEnabled == b.collisionEnabled && a.restOffset == b.restOffset;
}

template <typename Shape>
bool SamePose(const Shape& a, const Shape& b) noexcept {
    return a.center == b.center && a.rotation.pitch == b.rotation.pitch &&
           a.rotation.yaw == b.rotation.yaw && a.rotation.roll == b.rotation.roll;
}

// bulk 참조를 뺀 모든 값이 그대로인지다(비교는 딱 맞게 — 글이 값을 바꾸지 않는다).
bool SameClip(const CollisionClip& a, const CollisionClip& b) noexcept {
    const SimpleCollision& x = a.shapes;
    const SimpleCollision& y = b.shapes;
    if (x.spheres.Size() != 1 || y.spheres.Size() != 1 || x.boxes.Size() != 1 ||
        y.boxes.Size() != 1 || x.capsules.Size() != 1 || y.capsules.Size() != 1 ||
        x.taperedCapsules.Size() != 1 || y.taperedCapsules.Size() != 1 || x.cylinders.Size() != 1 ||
        y.cylinders.Size() != 1 || x.convexes.Size() != 2 || y.convexes.Size() != 2 ||
        a.convexes.Size() != 2 || b.convexes.Size() != 2) {
        return false;
    }

    bool same = SameCommon(x.spheres[0], y.spheres[0]) &&
                x.spheres[0].center == y.spheres[0].center &&
                x.spheres[0].radius == y.spheres[0].radius;
    same = same && SameCommon(x.boxes[0], y.boxes[0]) && SamePose(x.boxes[0], y.boxes[0]) &&
           x.boxes[0].size == y.boxes[0].size;
    same = same && SameCommon(x.capsules[0], y.capsules[0]) &&
           SamePose(x.capsules[0], y.capsules[0]) && x.capsules[0].radius == y.capsules[0].radius &&
           x.capsules[0].length == y.capsules[0].length;
    same = same && SameCommon(x.taperedCapsules[0], y.taperedCapsules[0]) &&
           SamePose(x.taperedCapsules[0], y.taperedCapsules[0]) &&
           x.taperedCapsules[0].radius0 == y.taperedCapsules[0].radius0 &&
           x.taperedCapsules[0].radius1 == y.taperedCapsules[0].radius1 &&
           x.taperedCapsules[0].length == y.taperedCapsules[0].length;
    same = same && SameCommon(x.cylinders[0], y.cylinders[0]) &&
           SamePose(x.cylinders[0], y.cylinders[0]) &&
           x.cylinders[0].radius == y.cylinders[0].radius &&
           x.cylinders[0].length == y.cylinders[0].length;
    for (usize index = 0; same && index < x.convexes.Size(); ++index) {
        const Transform& left = x.convexes[index].transform;
        const Transform& right = y.convexes[index].transform;
        same = SameCommon(x.convexes[index], y.convexes[index]) &&
               left.translation == right.translation && left.scale == right.scale &&
               left.rotation.x == right.rotation.x && left.rotation.y == right.rotation.y &&
               left.rotation.z == right.rotation.z && left.rotation.w == right.rotation.w &&
               SameGeometry(a.convexes[index], b.convexes[index]);
    }

    return same;
}

bool IsEmptyClip(const CollisionClip& clip) noexcept {
    return clip.shapes.ElementCount() == 0 && clip.convexes.IsEmpty();
}

const Package* PackageOf(EditorPackageSet& set, uint64 id) noexcept {
    const EditorPackageInfo* info = set.Find(FixedId(id));
    if (info == nullptr) {
        return nullptr;
    }

    auto package = set.Registry().Resolve<Package>(set.Access(), info->package);
    if (!package) {
        return nullptr;
    }

    auto value = package.Value().Get();
    return value ? value.Value() : nullptr;
}

} // namespace

// 글로 썼다가 읽으면 모든 종류의 모든 값이 그대로다. 앞에 빈칸이 있어도 충돌 글로 알아본다.
TEST(CollisionClip_TextRoundTrip) {
    NameScene scene;
    REQUIRE(scene.ready);
    CollisionClip clip(scene.allocator);
    REQUIRE(MakeClip(clip, scene.Intern("Wheel \"front\"\n앞")));
    StringBuilder text(scene.allocator);
    REQUIRE(WriteCollisionText(clip, scene.names, text));
    CHECK(IsCollisionText(text.View()));

    CollisionClip read(scene.allocator);
    REQUIRE(ReadCollisionText(text.View(), scene.names, read));
    CHECK(SameClip(clip, read));
    for (const CollisionConvex& convex : read.shapes.convexes) {
        CHECK(convex.vertices.IsEmpty() && convex.indices.IsEmpty());
    }

    StringBuilder spaced(scene.allocator);
    REQUIRE(spaced.TryAppend(" \r\n\t") && spaced.TryAppend(text.View()));
    CHECK(IsCollisionText(spaced.View()));
    REQUIRE(ReadCollisionText(spaced.View(), scene.names, read));
    CHECK(SameClip(clip, read));

    // 빈 clip도 글이고, 모르는 키는 지나간다.
    REQUIRE(ReadCollisionText(R"({"rocksCollision":1})", scene.names, read));
    CHECK(IsEmptyClip(read));
    CHECK(ReadCollisionText(R"({"rocksCollision":1,"later":[1,{"a":2}]})", scene.names, read));
}

// 충돌 글이 아닌 글과 규칙에 어긋난 글은 CorruptData, 다른 판은 Unsupported이고 out은 빈다.
TEST(CollisionClip_TextRejects) {
    NameScene scene;
    REQUIRE(scene.ready);
    for (const StringView text :
         {StringView(""), StringView("hello"), StringView("{"), StringView("{}"), StringView("[1]"),
          StringView(R"({"other":1})"), StringView(R"("rocksCollision")")}) {
        CHECK(!IsCollisionText(text));
    }

    struct Row {
        StringView text;
        ErrorCode error;
    };
    // 바른 구 하나에서 한 군데씩 틀리게 한 글이다.
    const Row rows[] = {
        {"", ErrorCode::CorruptData},
        {"hello", ErrorCode::CorruptData},
        {"[1]", ErrorCode::CorruptData},
        {R"({"other":1})", ErrorCode::CorruptData},
        {R"({"rocksCollision":"1"})", ErrorCode::CorruptData},
        {R"({"rocksCollision":2})", ErrorCode::Unsupported},
        {R"({"rocksCollision":1.5})", ErrorCode::Unsupported},
        {R"({"rocksCollision":1,"spheres":{}})", ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[1]})", ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{}]})", ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":1,"collision":3,"restOffset":0,"center":[0,0,0],"radius":5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":99,"restOffset":0,"center":[0,0,0],"radius":5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":-1,"restOffset":0,"center":[0,0,0],"radius":5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0,"center":[0,0],"radius":5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0,"center":[0,0,"x"],"radius":5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0,"center":[0,0,0],"radius":1e99}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0,"center":[0,0,0],"radius":-5}]})",
         ErrorCode::CorruptData},
        {R"({"rocksCollision":1,"spheres":[{"name":7,"mass":true,"collision":3,"restOffset":0,"center":[0,0,0],"radius":5}]})",
         ErrorCode::CorruptData},
    };
    CollisionClip read(scene.allocator);
    for (const Row& row : rows) {
        REQUIRE(ReadCollisionText(
            R"({"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0,"center":[0,0,0],"radius":5}]})",
            scene.names, read));
        CHECK(read.shapes.spheres.Size() == 1);
        const auto result = ReadCollisionText(row.text, scene.names, read);
        CHECK(!result && result.Error() == row.error);
        CHECK(IsEmptyClip(read));
    }
}

// 볼록 형상의 점과 삼각형도 규칙대로 본다.
TEST(CollisionClip_TextRejectsConvexGeometry) {
    NameScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Head =
        R"({"rocksCollision":1,"convexes":[{"mass":true,"collision":3,"restOffset":0,"translation":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1],)";
    struct Row {
        StringView geometry;
        bool accepted;
    };
    const Row rows[] = {
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9],"indices":[0,1,2])", true},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9],"indices":[])", true},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9])", false},
        {R"("indices":[0,1,2])", false},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0],"indices":[])", false},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,"9"],"indices":[])", false},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9],"indices":[0,1,4])", false},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9],"indices":[0,1])", false},
        {R"("vertices":[0,0,0,9,0,0,0,9,0,0,0,9],"indices":[0,1,-2])", false},
        {R"("vertices":[],"indices":[])", false},
    };
    for (const Row& row : rows) {
        StringBuilder text(scene.allocator);
        REQUIRE(text.TryAppend(Head) && text.TryAppend(row.geometry) && text.TryAppend("}]}"));
        CollisionClip read(scene.allocator);
        const auto result = ReadCollisionText(text.View(), scene.names, read);
        CHECK(result.IsOk() == row.accepted);
        CHECK(row.accepted || (result.Error() == ErrorCode::CorruptData && IsEmptyClip(read)));
    }
}

// 유한하지 않은 값과 짝이 맞지 않는 볼록 형상은 쓰지 않는다.
TEST(CollisionClip_TextWriteRejects) {
    NameScene scene;
    REQUIRE(scene.ready);
    CollisionClip clip(scene.allocator);
    CollisionSphere sphere;
    sphere.radius = platform::PlatformMath::Infinity<float>();
    REQUIRE(clip.shapes.spheres.TryPushBack(sphere));
    StringBuilder text(scene.allocator);
    CHECK(WriteCollisionText(clip, scene.names, text).Error() == ErrorCode::InvalidArgument);

    CollisionClip unpaired(scene.allocator);
    REQUIRE(unpaired.shapes.convexes.TryPushBack(CollisionConvex{}));
    CHECK(WriteCollisionText(unpaired, scene.names, text).Error() == ErrorCode::InvalidArgument);
}

// 더하기는 배열 끝에 붙이고 더한 형상을 적는다. 상한을 넘거나 할당이 실패하면 그대로다.
TEST(CollisionClip_Append) {
    NameScene scene;
    REQUIRE(scene.ready);
    CollisionClip clip(scene.allocator);
    REQUIRE(MakeClip(clip, Name{}));
    SimpleCollision collision(scene.allocator);
    REQUIRE(collision.boxes.TryPushBack(CollisionBox{}));
    Array<CollisionShapeRef> added(scene.allocator);
    REQUIRE(AppendCollisionClip(collision, clip, &added));
    CHECK(collision.ElementCount() == clip.shapes.ElementCount() + 1);
    CHECK(added.Size() == clip.shapes.ElementCount());
    usize boxes = 0;
    usize convexes = 0;
    for (const CollisionShapeRef& shape : added) {
        CHECK(HasCollisionShape(collision, shape));
        if (shape.kind == SimpleCollisionShapeKind::Box) {
            CHECK(shape.index == 1);
            ++boxes;
        }

        if (shape.kind == SimpleCollisionShapeKind::Convex) {
            CHECK(shape.index == convexes);
            ++convexes;
        }
    }

    CHECK(boxes == 1 && convexes == 2);
    REQUIRE(AppendCollisionClip(collision, clip));

    REQUIRE(collision.spheres.TryResize(CollisionMaxElements - collision.ElementCount() +
                                        collision.spheres.Size() - clip.shapes.ElementCount() + 1));
    const usize full = collision.ElementCount();
    CHECK(AppendCollisionClip(collision, clip, &added).Error() == ErrorCode::CapacityExceeded);
    CHECK(collision.ElementCount() == full && added.Size() == clip.shapes.ElementCount());
}

TEST(CollisionClip_AppendAllocationFailureKeepsBoth) {
    SystemAllocator system;
    CollisionClip clip(system);
    REQUIRE(MakeClip(clip, Name{}));
    bool succeeded = false;
    for (uint64 attempt = 1; !succeeded && attempt < MaxAllocations; ++attempt) {
        test::NFailAllocator failing(system);
        SimpleCollision collision(failing);
        Array<CollisionShapeRef> added(failing);
        failing.FailOnAttempt(attempt);
        const auto result = AppendCollisionClip(collision, clip, &added);
        succeeded = result.IsOk();
        const usize expected = succeeded ? clip.shapes.ElementCount() : 0;
        CHECK(collision.ElementCount() == expected && added.Size() == expected);
        CHECK(succeeded || result.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
}

// 어느 할당이 실패해도 읽기는 오류로 끝나고 out은 빈다.
TEST(CollisionClip_TextReadAllocationFailure) {
    NameScene scene;
    REQUIRE(scene.ready);
    CollisionClip clip(scene.allocator);
    REQUIRE(MakeClip(clip, scene.Intern("Part")));
    StringBuilder text(scene.allocator);
    REQUIRE(WriteCollisionText(clip, scene.names, text));
    bool succeeded = false;
    for (uint64 attempt = 1; !succeeded && attempt < MaxAllocations; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        CollisionClip read(failing);
        failing.FailOnAttempt(attempt);
        const auto result = ReadCollisionText(text.View(), scene.names, read);
        succeeded = result.IsOk();
        CHECK(succeeded ? SameClip(clip, read)
                        : result.Error() == ErrorCode::OutOfMemory && IsEmptyClip(read));
    }

    CHECK(succeeded);
}

// 한 패키지의 충돌을 다른 패키지로 옮긴다. 옮긴 참조는 대상 패키지의 것이고, 떼면 clip에 남지
// 않는다.
TEST(CollisionClip_CopyBetweenPackages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.set;
    REQUIRE(set.Open(FixedId(HeroId)) && set.Open(FixedId(VillainId)));
    const Package* hero = PackageOf(set, HeroId);
    const Package* villain = PackageOf(set, VillainId);
    REQUIRE(hero != nullptr && villain != nullptr);

    CollisionClip made(env.allocator);
    REQUIRE(MakeClip(made, Name{}));
    REQUIRE(StageCollisionClip(made, set, FixedId(HeroId)));
    SimpleCollision collision(env.allocator);
    REQUIRE(AppendCollisionClip(collision, made));

    CollisionClip copied(env.allocator);
    REQUIRE(CopyCollision(collision, *hero, copied));
    CHECK(SameClip(made, copied));
    for (const CollisionConvex& convex : copied.shapes.convexes) {
        CHECK(convex.vertices.IsEmpty() && convex.indices.IsEmpty());
    }

    REQUIRE(StageCollisionClip(copied, set, FixedId(VillainId)));
    CollisionClip again(env.allocator);
    REQUIRE(CopyCollision(copied.shapes, *villain, again));
    CHECK(SameClip(made, again));

    // 고른 것만, 부른 차례대로 담는다.
    const CollisionShapeRef picked[] = {{SimpleCollisionShapeKind::Convex, 1},
                                        {SimpleCollisionShapeKind::Box, 0},
                                        {SimpleCollisionShapeKind::Convex, 0}};
    REQUIRE(CopyCollisionShapes(collision, *hero, picked, again));
    CHECK(again.shapes.ElementCount() == 3 && again.convexes.Size() == 2);
    CHECK(SameGeometry(again.convexes[0], made.convexes[1]));
    CHECK(SameGeometry(again.convexes[1], made.convexes[0]));

    // 없는 형상과 읽을 수 없는 점은 오류이고 out은 빈다.
    const CollisionShapeRef missing[] = {{SimpleCollisionShapeKind::Sphere, 0},
                                         {SimpleCollisionShapeKind::Sphere, 1}};
    CHECK(CopyCollisionShapes(collision, *hero, missing, again).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(IsEmptyClip(again));
    const CollisionShapeRef none[] = {{SimpleCollisionShapeKind::None, 0}};
    CHECK(CopyCollisionShapes(collision, *hero, none, again).Error() == ErrorCode::InvalidArgument);

    const CollisionConvex staged = copied.shapes.convexes[0];
    UnstageCollisionClip(copied, set, FixedId(VillainId));
    for (const CollisionConvex& convex : copied.shapes.convexes) {
        CHECK(convex.vertices.IsEmpty() && convex.indices.IsEmpty());
    }

    CHECK(set.UnstageBulk(FixedId(VillainId), staged.vertices).Error() == ErrorCode::NotFound);
    CHECK(set.UnstageBulk(FixedId(VillainId), staged.indices).Error() == ErrorCode::NotFound);
    REQUIRE(copied.shapes.convexes.Size() == 2);
    copied.shapes.convexes[0] = staged;
    CHECK(!CopyCollision(copied.shapes, *villain, again));
    CHECK(IsEmptyClip(again));
}

// 중간의 볼록 형상을 옮기지 못하면 앞의 것도 뗀다.
TEST(CollisionClip_StageFailureUnstages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.set;
    CollisionClip clip(env.allocator);
    REQUIRE(MakeClip(clip, Name{}));
    CHECK(StageCollisionClip(clip, set, FixedId(HeroId)).Error() == ErrorCode::NotFound);

    REQUIRE(set.Open(FixedId(HeroId)));
    clip.convexes[1].vertices.Clear();
    CHECK(!StageCollisionClip(clip, set, FixedId(HeroId)));
    for (const CollisionConvex& convex : clip.shapes.convexes) {
        CHECK(convex.vertices.IsEmpty() && convex.indices.IsEmpty());
    }

    (void)clip.convexes.TryPopBack();
    CHECK(StageCollisionClip(clip, set, FixedId(HeroId)).Error() == ErrorCode::InvalidArgument);
    CHECK(!set.Find(FixedId(HeroId))->dirty);
}

} // namespace collision_clip_tests_file
