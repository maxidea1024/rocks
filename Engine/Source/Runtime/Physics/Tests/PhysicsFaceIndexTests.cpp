// hit의 삼각형 번호 시험이다(Docs/Design/PhysicsModule 4.5절 faceIndex — UE bReturnFaceIndex):
// 형상을 만들며 순서가 바뀌거나 삼각형이 빠져도 원소의 번호이고, 쿠킹 형상·슬롯이 많아 나뉜
// 메시·정점을 바꾼 메시·heightfield도 같다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

namespace physics_face_index_tests_file {

using namespace rocks;

namespace {

constexpr uint32 FaceMaxBodies = 16;
constexpr uint32 FaceMaxBodyPairs = 64;
constexpr uint32 FaceMaxContacts = 64;
constexpr uint32 FaceTempBytes = 1024u * 1024u;
constexpr double FaceSpacing = 100.0;
constexpr double FaceTraceTop = 500.0;
constexpr double FaceSphereRadius = 5.0;
// 한 슬롯에 띠 하나씩이면 메시 하나에 담지 못하는 띠 수다.
constexpr usize ManyStrips = MaxCookedTriangleSlots + 3;
constexpr usize FewStrips = 5;
// Release는 실행 중 메시·heightfield를 만들지 않는다(쿠킹 형상과 deformable만 쓴다).
constexpr bool FaceRuntimeShapes = ROCKS_BUILD_RELEASE == 0;

Allocator& FaceAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 띠 strip은 y ∈ [strip, strip + 1] × FaceSpacing, x ∈ [0, FaceSpacing]인 수평 사각형이고 앞면이
// 위다. 삼각형 2·strip은 x가 y보다 큰 쪽, 2·strip + 1은 작은 쪽이다. 띠 0의 앞에 넓이 0
// 삼각형 하나를, 띠 1의 앞에 띠 0의 첫 삼각형과 같은 것을 끼운다(번호가 밀린다).
constexpr usize DegenerateFace = 0;
constexpr usize DuplicateFace = 3;

usize FaceOf(usize strip, usize half) noexcept {
    return strip * 2 + half + (strip == 0 ? 1 : 2);
}

SharedPtr<TriangleMeshData> Strips(usize count, bool slots) noexcept {
    auto made = SharedPtr<TriangleMeshData>::TryMake(FaceAllocator(), FaceAllocator());
    if (!made) {
        return {};
    }

    TriangleMeshData& data = *made.Value();
    bool filled = true;
    auto triangle = [&](uint32 a, uint32 b, uint32 c, usize slot) noexcept {
        filled = filled && data.indices.TryPushBack(a).IsOk() &&
                 data.indices.TryPushBack(b).IsOk() && data.indices.TryPushBack(c).IsOk() &&
                 (!slots || data.materialSlots.TryPushBack(static_cast<uint16>(slot)).IsOk());
    };

    for (usize row = 0; row <= count; ++row) {
        const double y = static_cast<double>(row) * FaceSpacing;
        filled = filled && data.vertices.TryPushBack(Vec3d(0.0, y, 0.0)).IsOk() &&
                 data.vertices.TryPushBack(Vec3d(FaceSpacing, y, 0.0)).IsOk();
    }

    for (usize strip = 0; strip < count; ++strip) {
        const uint32 first = static_cast<uint32>(strip * 2);
        if (strip == 0) {
            triangle(0, 1, 1, 0);
        } else if (strip == 1) {
            triangle(0, 1, 3, 0);
        }

        // 기하 앞면(Cross(b − a, c − a))이 +Z다.
        triangle(first, first + 1, first + 3, strip);
        triangle(first, first + 3, first + 2, strip);
    }

    return filled ? Move(made.Value()) : SharedPtr<TriangleMeshData>{};
}

struct FaceScene {
    FaceScene() noexcept {
        PhysicsSettings physics;
        physics.maxBodies = FaceMaxBodies;
        physics.maxBodyPairs = FaceMaxBodyPairs;
        physics.maxContactConstraints = FaceMaxContacts;
        physics.tempAllocatorBytes = FaceTempBytes;
        auto created = physics::JoltPhysicsScene::Create(allocator, physics, nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{1, ++tags, 1};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.motion = BodyMotion::Static;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        auto created = scene->CreateBody(desc);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // (x, y)에서 아래로 쏜 질의가 맞힌 삼각형 번호다(맞지 않으면 -2).
    int32 FaceAt(double x, double y, bool requested = true,
                 const CollisionShape* shape = nullptr) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
        QueryParams params;
        params.traceComplex = true;
        params.returnFaceIndex = requested;
        const Vec3d top(x, y, FaceTraceTop);
        const Vec3d bottom(x, y, -FaceTraceTop);
        HitResult hit;
        auto traced =
            shape == nullptr
                ? scene->TraceLine(top, bottom, filter, params, TraceMode::First, &hit, nullptr)
                : scene->TraceShape(top, bottom, Quatd::Identity(), *shape, filter, params,
                                    TraceMode::First, &hit, nullptr);
        return traced && traced.Value() ? hit.faceIndex : -2;
    }

    // 띠마다 두 삼각형 안에서 쏜 ray의 번호가 원소의 번호인지다.
    bool StripsMatch(usize count) noexcept {
        for (usize strip = 0; strip < count; ++strip) {
            const double base = static_cast<double>(strip);
            if (FaceAt(0.75 * FaceSpacing, (base + 0.25) * FaceSpacing) !=
                    static_cast<int32>(FaceOf(strip, 0)) ||
                FaceAt(0.25 * FaceSpacing, (base + 0.75) * FaceSpacing) !=
                    static_cast<int32>(FaceOf(strip, 1))) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

} // namespace

// 넓이 0인 삼각형과 중복 삼각형이 빠져도 나머지 번호는 원소의 것이다. 중복은 앞의 것이 남는다.
TEST(PhysicsFaceIndex_TriangleMesh) {
    FaceScene scene;
    REQUIRE(scene.scene);
    SharedPtr<TriangleMeshData> strips = Strips(FewStrips, false);
    REQUIRE(strips);
    CHECK(FaceOf(0, 0) == DegenerateFace + 1);
    CHECK(FaceOf(1, 0) == DuplicateFace + 1);
    const BodyShapeElement ground[] = {BodyShapeElement::DeformableTriangleMesh(strips)};
    const PhysicsBodyHandle body = scene.Add(ground);
    REQUIRE(!body.IsNull());
    CHECK(scene.StripsMatch(FewStrips));

    // 고르지 않으면 채우지 않는다.
    CHECK(scene.FaceAt(0.75 * FaceSpacing, 0.25 * FaceSpacing, false) == NoHitFaceIndex);

    // 형상 질의도 같다.
    const CollisionShape sphere = CollisionShape::Sphere(FaceSphereRadius);
    CHECK(scene.FaceAt(0.75 * FaceSpacing, 2.25 * FaceSpacing, true, &sphere) ==
          static_cast<int32>(FaceOf(2, 0)));

    // 정점을 바꿔 한 삼각형이 넓이를 잃어도 나머지 번호는 그대로다.
    Array<Vec3d> moved(scene.allocator);
    REQUIRE(moved.TryAppend(strips->vertices.View()));
    moved[0] = moved[1];
    REQUIRE(scene.scene->ReplaceDeformableVertices(body, moved.View()));
    CHECK(scene.FaceAt(0.75 * FaceSpacing, 2.25 * FaceSpacing) == static_cast<int32>(FaceOf(2, 0)));
    CHECK(scene.FaceAt(0.25 * FaceSpacing, 3.75 * FaceSpacing) == static_cast<int32>(FaceOf(3, 1)));
}

// 슬롯이 한도를 넘어 메시가 나뉘어도 번호는 원소의 것이다.
TEST(PhysicsFaceIndex_SplitMesh) {
    FaceScene scene;
    REQUIRE(scene.scene);
    SharedPtr<TriangleMeshData> strips = Strips(ManyStrips, true);
    REQUIRE(strips);
    const BodyShapeElement ground[] = {BodyShapeElement::DeformableTriangleMesh(Move(strips))};
    REQUIRE(!scene.Add(ground).IsNull());
    CHECK(scene.StripsMatch(ManyStrips));
}

// 쿠킹 형상만 가진 원소도 같은 번호를 준다.
TEST(PhysicsFaceIndex_CookedMesh) {
    FaceScene scene;
    REQUIRE(scene.scene);
    SharedPtr<TriangleMeshData> strips = Strips(FewStrips, true);
    REQUIRE(strips);
    auto cooked = SharedPtr<CookedShape>::TryMake(FaceAllocator(), FaceAllocator());
    REQUIRE(cooked);
    REQUIRE(CookTriangleMeshShape(strips->vertices.View(), strips->indices.View(),
                                  PhysicsSettings{}, *cooked.Value(),
                                  strips->materialSlots.View()));
    const BodyShapeElement ground[] = {BodyShapeElement::CookedTriangleMesh(Move(cooked.Value()))};
    REQUIRE(!scene.Add(ground).IsNull());
    CHECK(scene.StripsMatch(FewStrips));
}

// heightfield 번호는 칸 × 2 + 칸 안 삼각형이다. 물리 라이브러리가 표본 수를 올려도(2·3·5개)
// 칸은 원래 표본 수로 센다. 칸의 첫 삼각형은 x가 y보다 큰 쪽이다(UE와 같다).
TEST(PhysicsFaceIndex_Heightfield) {
    if constexpr (!FaceRuntimeShapes) {
        return;
    }

    for (const uint32 samples : {2u, 3u, 4u, 5u}) {
        FaceScene scene;
        REQUIRE(scene.scene);
        auto data = SharedPtr<HeightfieldData>::TryMake(FaceAllocator(), FaceAllocator());
        REQUIRE(data);
        data.Value()->sampleCount = samples;
        data.Value()->sampleScale = Vec3d(FaceSpacing, FaceSpacing, 1.0);
        for (uint32 index = 0; index < samples * samples; ++index) {
            REQUIRE(data.Value()->heights.TryPushBack(static_cast<uint16>(HeightfieldZeroHeight)));
        }

        const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(Move(data.Value()))};
        REQUIRE(!scene.Add(ground).IsNull());
        const uint32 cells = samples - 1;
        for (uint32 y = 0; y < cells; ++y) {
            for (uint32 x = 0; x < cells; ++x) {
                const int32 first =
                    static_cast<int32>((y * cells + x) * HeightfieldTrianglesPerCell);
                CHECK(scene.FaceAt((x + 0.75) * FaceSpacing, (y + 0.25) * FaceSpacing) == first);
                CHECK(scene.FaceAt((x + 0.25) * FaceSpacing, (y + 0.75) * FaceSpacing) ==
                      first + 1);
            }
        }
    }
}

// 삼각형이 없는 형상은 번호가 없다.
TEST(PhysicsFaceIndex_SimpleShape) {
    FaceScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement box[] = {
        BodyShapeElement::Box(Vec3d(FaceSpacing, FaceSpacing, FaceSpacing))};
    REQUIRE(!scene.Add(box).IsNull());
    CHECK(scene.FaceAt(0.0, 0.0) == NoHitFaceIndex);
}

} // namespace physics_face_index_tests_file
