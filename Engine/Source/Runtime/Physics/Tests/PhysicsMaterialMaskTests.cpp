// 물리 재질 마스크를 쓰는 질의의 시험이다(Docs/Design/PhysicsModule 14.10절 장면): 맞은 점의 색이
// hit의 물리 재질을 고르고, 회전·배율·거울상·먼 원점·weld·여러 원소·나뉜 메시에서도 같다. 색이나
// UV가 없으면 삼각형의 재질이다. 접촉에는 쓰지 않는다. hit의 UV 찾기(14.11절)도 같은 사각형으로
// 본다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Collision/BodyMaterial.h>
#include <Collision/CollisionShape.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMaterialMask.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>

namespace physics_material_mask_tests_file {

using namespace rocks;

namespace {

constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
constexpr uint32 ChildTag = 1000;
// 사각형의 반폭(cm)이다. z = 0 평면이고 앞면이 +Z다.
constexpr double QuadHalf = 100.0;
constexpr double TraceReach = 50.0;
constexpr usize QuadVertices = 4;
constexpr uint32 QuadTriangles = 2;
constexpr uint32 UvChannels = 2;
// 슬롯 수가 이보다 많으면 Jolt 메시를 나눈다.
constexpr usize SlotsBeyondJoltLimit = 33;
constexpr uint8 MaskSurface = 7;
// 마스크 색 재질의 반발이다(표면 재질 기본값 0.3과 구별한다 — Plume PUR18 hit 계수).
constexpr double MaskRestitution = 0.8;
constexpr float StepSeconds = 1.0f / 60.0f;

AssetId MaterialOf(uint64 number) noexcept {
    return AssetId{Guid{0x4d41534b4d415445ull, number}};
}

// 삼각형 슬롯의 재질이다. 마스크가 고르지 않으면 이것이다.
constexpr uint64 SurfaceNumber = 100;
// 색 color의 재질 번호다.
constexpr uint64 ColorNumber = 1;

// 사각형 안의 한 점과 그 점의 재질 번호다. 그림은 2 × 2이고 윗줄이 빨강·초록, 아랫줄이
// 파랑·흰색이다. 흰색에는 재질이 없다. 대각선으로 나뉜 두 삼각형의 점을 모두 본다.
struct Sample {
    double x;
    double y;
    uint64 material;
};

constexpr Sample Samples[] = {
    {-70.0, -20.0, ColorNumber + 0}, {-20.0, -70.0, ColorNumber + 0},
    {70.0, -20.0, ColorNumber + 1},  {20.0, -70.0, ColorNumber + 1},
    {-70.0, 20.0, ColorNumber + 2},  {-20.0, 70.0, ColorNumber + 2},
    {70.0, 20.0, SurfaceNumber},     {20.0, 70.0, SurfaceNumber},
};

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = 16;
    settings.maxBodyPairs = 64;
    settings.maxContactConstraints = 256;
    settings.tempAllocatorBytes = 4u * 1024u * 1024u;
    return settings;
}

// 2 × 2 마스크다. white가 거짓이면 오른쪽 아래 텍셀은 모르는 색이다.
SharedPtr<const TriangleMaterialMask> MakeMask(Allocator& allocator, uint32 uvChannel = 0,
                                               bool white = true) noexcept {
    auto texels = SharedPtr<MaterialMaskData>::TryMake(allocator, allocator);
    auto mask = SharedPtr<TriangleMaterialMask>::TryMake(allocator);
    if (!texels || !mask) {
        return {};
    }

    MaterialMaskData& data = *texels.Value();
    data.width = 2;
    data.height = 2;
    data.uvChannel = uvChannel;
    const auto cell = [](MaterialMaskColor left, uint8 right) noexcept {
        return static_cast<uint8>(static_cast<uint8>(left) | (right << 4));
    };
    const uint8 last = white ? static_cast<uint8>(MaterialMaskColor::White) : MaterialMaskNoColor;
    if (!data.cells.TryPushBack(
            cell(MaterialMaskColor::Red, static_cast<uint8>(MaterialMaskColor::Green))) ||
        !data.cells.TryPushBack(cell(MaterialMaskColor::Blue, last))) {
        return {};
    }

    for (const MaterialMaskColor color :
         {MaterialMaskColor::Red, MaterialMaskColor::Green, MaterialMaskColor::Blue}) {
        BodyMaterial material;
        material.friction = 0.0;
        material.frictionCombineMode = CombineMode::Min;
        material.surfaceType = MaskSurface;
        material.restitution = MaskRestitution;
        material.source = MaterialOf(ColorNumber + static_cast<uint64>(color));
        mask.Value()->SetMaterial(color, material);
    }

    mask.Value()->mask = SharedPtr<const MaterialMaskData>(Move(texels.Value()));
    return SharedPtr<const TriangleMaterialMask>(Move(mask.Value()));
}

// 사각형 하나를 mesh에 더한다. 모든 정점을 shift만큼 옮긴다.
bool AddQuad(TriangleMeshData& mesh, const Vec3d& shift, uint16 slot) noexcept {
    const Vec3d corners[QuadVertices] = {
        Vec3d(-QuadHalf, -QuadHalf, 0.0), Vec3d(QuadHalf, -QuadHalf, 0.0),
        Vec3d(QuadHalf, QuadHalf, 0.0), Vec3d(-QuadHalf, QuadHalf, 0.0)};
    const auto first = static_cast<uint32>(mesh.vertices.Size());
    bool added = true;
    for (const Vec3d& corner : corners) {
        added = added && mesh.vertices.TryPushBack(corner + shift).IsOk();
    }

    for (const uint32 index : {0u, 1u, 2u, 0u, 2u, 3u}) {
        added = added && mesh.indices.TryPushBack(first + index).IsOk();
    }

    for (uint32 triangle = 0; triangle < QuadTriangles; ++triangle) {
        added = added && mesh.materialSlots.TryPushBack(slot).IsOk();
    }

    return added;
}

// 사각형들의 모서리 UV다. 채널 1은 (x, y) → (u, v)이고 채널 0은 위치와 무관한 값이라 채널을 잘못
// 읽으면 드러난다. swapped면 두 채널을 바꾼다.
SharedPtr<const TriangleUvData> MakeUvs(Allocator& allocator, const TriangleMeshData& mesh,
                                        bool swapped) noexcept {
    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    TriangleUvData& data = *made.Value();
    data.channelCount = UvChannels;
    data.triangleCount = static_cast<uint32>(mesh.indices.Size() / TriangleMeshIndicesPerTriangle);
    for (uint32 channel = 0; channel < UvChannels; ++channel) {
        const bool mapped = (channel == 1) != swapped;
        for (const uint32 index : mesh.indices) {
            // 사각형 안의 자리는 정점의 차례로 정해진다(AddQuad).
            const uint32 corner = index % QuadVertices;
            const float u = corner == 1 || corner == 2 ? 1.0f : 0.0f;
            const float v = corner >= 2 ? 1.0f : 0.0f;
            if (!data.uvs.TryPushBack(mapped ? Vec2(u, v) : Vec2(0.1f, 0.1f))) {
                return {};
            }
        }
    }

    return SharedPtr<const TriangleUvData>(Move(made.Value()));
}

// mesh의 원소다. cooked면 쿠킹 형상만 쓴다.
BodyShapeElement ElementOf(Allocator& allocator, SharedPtr<TriangleMeshData> mesh, bool cooked,
                           bool swapped = false) noexcept {
    SharedPtr<const TriangleUvData> uvs = MakeUvs(allocator, *mesh, swapped);
    BodyShapeElement element;
    if (cooked) {
        auto shape = SharedPtr<CookedShape>::TryMake(allocator, allocator);
        if (shape &&
            CookTriangleMeshShape(mesh->vertices.View(), mesh->indices.View(), TestSettings(),
                                  *shape.Value(), mesh->materialSlots.View())) {
            element = BodyShapeElement::CookedTriangleMesh(Move(shape.Value()));
        }
    } else {
        element = BodyShapeElement::TriangleMesh(Move(mesh));
    }

    element.triangleUvs = Move(uvs);
    // 양쪽에서 맞춘다.
    element.doubleSided = true;
    return element;
}

BodyShapeElement QuadElement(Allocator& allocator, bool cooked, const Vec3d& shift = Vec3d::Zero(),
                             uint16 slot = 0, bool swapped = false) noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!mesh || !AddQuad(*mesh.Value(), shift, slot)) {
        return BodyShapeElement::TriangleMesh({});
    }

    return ElementOf(allocator, Move(mesh.Value()), cooked, swapped);
}

// 실행 중 메시를 만들지 않는 구성은 쿠킹 형상만 본다.
constexpr bool RuntimeMeshes = ROCKS_BUILD_RELEASE == 0;

struct MaskScene {
    MaskScene() noexcept {
        surface.source = MaterialOf(SurfaceNumber);
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
        }

        settings.linearDamping = 0.0f;
        settings.angularDamping = 0.0f;
    }

    // masks가 비면 마스크 표가 없는 body다. 삼각형 재질 표는 슬롯마다 surface다.
    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Transform& at,
                          Span<const SharedPtr<const TriangleMaterialMask>> masks,
                          BodyMotion motion = BodyMotion::Static) noexcept {
        BodyMaterial table[SlotsBeyondJoltLimit];
        for (BodyMaterial& material : table) {
            material = surface;
        }

        BodyCreateDesc desc;
        desc.component = NextComponent();
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform = at;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.triangleMaterials = table;
        desc.triangleMasks = masks;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    ObjectHandle NextComponent() noexcept {
        last = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        return last;
    }

    // from에서 to로 쏜 line trace의 hit다.
    bool Trace(const Vec3d& from, const Vec3d& to, HitResult& hit, bool material = true) noexcept {
        QueryParams params;
        params.traceComplex = true;
        params.returnPhysicalMaterial = material;
        auto traced = scene->TraceLine(from, to, QueryFilter::ByObjectTypes(AnyType), params,
                                       TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    // 점마다 사각형의 앞과 뒤에서 쏘아 재질을 견준다. toWorld는 사각형 공간의 점을 월드로 옮긴다.
    template <typename ToWorld>
    void CheckSamples(ToWorld&& toWorld) noexcept {
        for (const Sample& sample : Samples) {
            for (const double side : {TraceReach, -TraceReach}) {
                HitResult hit;
                const bool found = Trace(toWorld(Vec3d(sample.x, sample.y, side)),
                                         toWorld(Vec3d(sample.x, sample.y, -side)), hit);
                CHECK(found);
                CHECK(hit.physicalMaterial == MaterialOf(sample.material));
                CHECK(hit.surfaceType == (sample.material == SurfaceNumber ? 0 : MaskSurface));
                // hit 계수는 맞은 재질(마스크 색 재질이나 표면 재질)의 값이다.
                const bool masked = sample.material != SurfaceNumber;
                CHECK(hit.friction == (masked ? 0.0 : surface.friction));
                CHECK(hit.restitution == (masked ? MaskRestitution : surface.restitution));
            }
        }
    }

    static constexpr uint32 AnyType = CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                      CollisionObjectTypeBit(CollisionChannel::WorldDynamic);

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    BodyMaterial surface;
    ObjectHandle last;
    uint32 tags = 0;
};

Transform At(const Vec3d& location, const Quatd& rotation, const Vec3d& scale) noexcept {
    Transform transform;
    transform.translation = location;
    transform.rotation = rotation;
    transform.scale = scale;
    return transform;
}

Quatd Tilted() noexcept {
    const Vec3d axis = Vec3d(1.0, -2.0, 0.5);
    return Quatd::FromUnitAxisAngle(axis * (1.0 / axis.Length()), 0.9);
}

} // namespace

// 점마다의 색이 재질을 고른다. 배치는 회전, 균일하지 않은 배율, 거울상 배율, 원점에서 먼 곳이다.
// 쿠킹 형상만 있는 원소도 같다.
TEST(PhysicsMaterialMask_PicksTheColorUnderTheHit) {
    const Vec3d distant(1.0e7, -2.0e7, 5.0e6);
    const Transform placements[] = {
        At(Vec3d::Zero(), Quatd::Identity(), Vec3d::One()),
        At(Vec3d(30.0, -40.0, 500.0), Tilted(), Vec3d::One()),
        At(Vec3d::Zero(), Tilted(), Vec3d(2.0, 0.5, 3.0)),
        At(Vec3d::Zero(), Quatd::Identity(), Vec3d(-1.0, 1.0, 1.0)),
        At(Vec3d::Zero(), Tilted(), Vec3d(1.0, -2.0, 1.0)),
        At(Vec3d::Zero(), Tilted(), Vec3d(-1.0, -1.5, -1.0)),
        At(distant, Tilted(), Vec3d(1.0, 1.0, -1.0)),
    };
    for (const bool cooked : {false, true}) {
        if (!cooked && !RuntimeMeshes) {
            continue;
        }

        for (const Transform& placement : placements) {
            MaskScene scene;
            REQUIRE(scene.scene);
            const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1)};
            REQUIRE(masks[0]);
            const BodyShapeElement elements[] = {QuadElement(scene.allocator, cooked)};
            REQUIRE(!scene.Add(elements, placement, masks).IsNull());
            scene.CheckSamples(
                [&](const Vec3d& point) noexcept { return placement.TransformPoint(point); });
        }
    }
}

// 원소가 여럿이면 맞은 원소의 UV를, 슬롯이 여럿이면 맞은 슬롯의 마스크를 읽는다. 슬롯이 많아 나뉜
// 메시도 같다.
TEST(PhysicsMaterialMask_ReadsTheHitElementAndSlot) {
    const bool cooked = !RuntimeMeshes;
    MaskScene scene;
    REQUIRE(scene.scene);
    // 슬롯 0은 채널 1을, 슬롯 1은 채널 0을 읽는다. 둘째 메시는 UV 채널이 바뀌어 있다.
    const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1),
                                                           MakeMask(scene.allocator, 0)};
    REQUIRE(masks[0] && masks[1]);
    const Vec3d shift(1000.0, 0.0, 0.0);
    BodyShapeElement box = BodyShapeElement::Box(Vec3d(10.0, 10.0, 10.0));
    box.center = Vec3d(-1000.0, 0.0, 0.0);
    const BodyShapeElement elements[] = {box, QuadElement(scene.allocator, cooked),
                                         QuadElement(scene.allocator, cooked, shift, 1, true)};
    REQUIRE(!scene.Add(elements, Transform{}, masks).IsNull());
    scene.CheckSamples([](const Vec3d& point) noexcept { return point; });
    scene.CheckSamples([&](const Vec3d& point) noexcept { return point + shift; });

    // 상자에는 마스크가 없다.
    HitResult hit;
    REQUIRE(scene.Trace(Vec3d(-1000.0, 0.0, 50.0), Vec3d(-1000.0, 0.0, -50.0), hit));
    CHECK(hit.physicalMaterial.IsNull());

    MaskScene split;
    REQUIRE(split.scene);
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(split.allocator, split.allocator);
    REQUIRE(mesh);
    for (usize slot = 0; slot < SlotsBeyondJoltLimit; ++slot) {
        REQUIRE(
            AddQuad(*mesh.Value(), shift * static_cast<double>(slot), static_cast<uint16>(slot)));
    }

    if constexpr (RuntimeMeshes) {
        SharedPtr<const TriangleMaterialMask> table[SlotsBeyondJoltLimit];
        table[SlotsBeyondJoltLimit - 1] = MakeMask(split.allocator, 1);
        const BodyShapeElement many[] = {ElementOf(split.allocator, Move(mesh.Value()), false)};
        REQUIRE(!split.Add(many, Transform{}, table).IsNull());
        split.CheckSamples([&](const Vec3d& point) noexcept {
            return point + shift * static_cast<double>(SlotsBeyondJoltLimit - 1);
        });
        // 마스크가 없는 슬롯이다.
        REQUIRE(split.Trace(Vec3d(-50.0, -50.0, 50.0), Vec3d(-50.0, -50.0, -50.0), hit));
        CHECK(hit.physicalMaterial == MaterialOf(SurfaceNumber));
    }
}

// weld한 자식은 자기 표를 쓴다. 루트의 표와 섞이지 않는다.
TEST(PhysicsMaterialMask_WeldedPart) {
    const bool cooked = !RuntimeMeshes;
    MaskScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1)};
    REQUIRE(masks[0]);
    const BodyShapeElement root[] = {QuadElement(scene.allocator, cooked)};
    const Transform rootAt = At(Vec3d(0.0, 0.0, 300.0), Tilted(), Vec3d::One());
    const PhysicsBodyHandle body = scene.Add(root, rootAt, {});
    REQUIRE(!body.IsNull());
    const BodyShapeElement child[] = {QuadElement(scene.allocator, cooked)};
    BodyWeldDesc weld;
    weld.component = ObjectHandle{FakeRegistry, ChildTag, FakeGeneration};
    weld.actor = weld.component;
    weld.geometry = child;
    weld.relative = At(Vec3d(0.0, 1000.0, 0.0), Tilted(), Vec3d(1.0, -2.0, 1.0));
    const BodyMaterial table[] = {scene.surface};
    weld.triangleMaterials = table;
    weld.triangleMasks = masks;
    REQUIRE(scene.scene->WeldBody(body, weld));
    scene.CheckSamples([&](const Vec3d& point) noexcept {
        return rootAt.TransformPoint(weld.relative.TransformPoint(point));
    });
    HitResult hit;
    REQUIRE(scene.Trace(rootAt.TransformPoint(Vec3d(-50.0, -50.0, 50.0)),
                        rootAt.TransformPoint(Vec3d(-50.0, -50.0, -50.0)), hit));
    CHECK(hit.physicalMaterial == MaterialOf(SurfaceNumber));
}

// 색을 모르는 텍셀, UV가 없는 원소, 없는 UV 채널, 삼각형 수가 모자란 UV는 삼각형의 재질이다.
TEST(PhysicsMaterialMask_FallsBackToTheTriangle) {
    enum class Lack : uint8 {
        Color,
        Uvs,
        Channel,
        Triangles
    };
    const bool cooked = !RuntimeMeshes;
    for (const Lack lack : {Lack::Color, Lack::Uvs, Lack::Channel, Lack::Triangles}) {
        MaskScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(
            scene.allocator, lack == Lack::Channel ? UvChannels : 1u, lack != Lack::Color)};
        REQUIRE(masks[0]);
        BodyShapeElement elements[] = {QuadElement(scene.allocator, cooked)};
        if (lack == Lack::Uvs) {
            elements[0].triangleUvs.Reset();
        } else if (lack == Lack::Triangles) {
            auto empty = SharedPtr<TriangleUvData>::TryMake(scene.allocator, scene.allocator);
            REQUIRE(empty);
            empty.Value()->channelCount = UvChannels;
            elements[0].triangleUvs = SharedPtr<const TriangleUvData>(Move(empty.Value()));
        }

        REQUIRE(!scene.Add(elements, Transform{}, masks).IsNull());
        HitResult hit;
        // 오른쪽 아래 텍셀이다.
        REQUIRE(scene.Trace(Vec3d(50.0, 60.0, 50.0), Vec3d(50.0, 60.0, -50.0), hit));
        CHECK(hit.physicalMaterial == MaterialOf(SurfaceNumber));
        REQUIRE(scene.Trace(Vec3d(-50.0, -60.0, 50.0), Vec3d(-50.0, -60.0, -50.0), hit));
        CHECK(hit.physicalMaterial ==
              MaterialOf(lack == Lack::Color ? ColorNumber : SurfaceNumber));
    }
}

// 표를 바꾸면 다음 질의부터 새 표다. 재질을 요청하지 않은 질의는 재질을 채우지 않는다. 없는 부분은
// 무시한다.
TEST(PhysicsMaterialMask_ReplacesTheTable) {
    MaskScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1)};
    REQUIRE(masks[0]);
    const BodyShapeElement elements[] = {QuadElement(scene.allocator, !RuntimeMeshes)};
    const PhysicsBodyHandle body = scene.Add(elements, Transform{}, {});
    REQUIRE(!body.IsNull());
    const auto material = [&]() noexcept {
        HitResult hit;
        CHECK(scene.Trace(Vec3d(-50.0, -60.0, 50.0), Vec3d(-50.0, -60.0, -50.0), hit));
        return hit.physicalMaterial;
    };
    CHECK(material() == MaterialOf(SurfaceNumber));
    scene.scene->SetBodyTriangleMasks(body, ObjectHandle{FakeRegistry, ChildTag, FakeGeneration},
                                      masks);
    CHECK(material() == MaterialOf(SurfaceNumber));
    scene.scene->SetBodyTriangleMasks(body, scene.last, masks);
    CHECK(material() == MaterialOf(ColorNumber));
    HitResult plain;
    REQUIRE(scene.Trace(Vec3d(-50.0, -60.0, 50.0), Vec3d(-50.0, -60.0, -50.0), plain, false));
    CHECK(plain.physicalMaterial.IsNull() && plain.surfaceType == 0);
    scene.scene->SetBodyTriangleMasks(body, scene.last, {});
    CHECK(material() == MaterialOf(SurfaceNumber));
}

// sweep은 닿은 점의 색이다. 겹친 채 시작해도 같다.
TEST(PhysicsMaterialMask_Sweep) {
    MaskScene scene;
    REQUIRE(scene.scene);
    const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1)};
    REQUIRE(masks[0]);
    const BodyShapeElement elements[] = {QuadElement(scene.allocator, !RuntimeMeshes)};
    REQUIRE(!scene.Add(elements, Transform{}, masks).IsNull());
    constexpr double Radius = 5.0;
    QueryParams params;
    params.traceComplex = true;
    params.returnPhysicalMaterial = true;
    const auto sweep = [&](const Vec3d& from, HitResult& hit) noexcept {
        auto traced = scene.scene->TraceShape(from, from - Vec3d(0.0, 0.0, 2.0 * TraceReach),
                                              Quatd::Identity(), CollisionShape::Sphere(Radius),
                                              QueryFilter::ByObjectTypes(MaskScene::AnyType),
                                              params, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    };
    for (const Sample& sample : Samples) {
        HitResult hit;
        REQUIRE(sweep(Vec3d(sample.x, sample.y, TraceReach), hit));
        CHECK(!hit.startPenetrating && hit.physicalMaterial == MaterialOf(sample.material));
    }

    for (const Sample& sample : Samples) {
        HitResult inside;
        REQUIRE(sweep(Vec3d(sample.x, sample.y, 0.5 * Radius), inside));
        CHECK(inside.startPenetrating && inside.physicalMaterial == MaterialOf(sample.material));
    }
}

// 접촉의 마찰은 마스크와 상관없다. 마찰이 없는 색 위에서도 마스크가 없을 때와 똑같이 느려진다.
TEST(PhysicsMaterialMask_ContactsIgnoreTheMask) {
    constexpr double BoxHalf = 10.0;
    constexpr double SlideSpeed = 200.0;
    constexpr int SettleSteps = 10;
    constexpr int SlideSteps = 15;
    double speeds[2] = {};
    for (const bool masked : {false, true}) {
        MaskScene scene;
        REQUIRE(scene.scene);
        const SharedPtr<const TriangleMaterialMask> masks[] = {MakeMask(scene.allocator, 1)};
        REQUIRE(masks[0]);
        const BodyShapeElement floor[] = {QuadElement(scene.allocator, !RuntimeMeshes)};
        const PhysicsBodyHandle quad =
            scene.Add(floor, At(Vec3d::Zero(), Quatd::Identity(), Vec3d(5.0, 5.0, 1.0)),
                      masked ? Span<const SharedPtr<const TriangleMaterialMask>>(masks)
                             : Span<const SharedPtr<const TriangleMaterialMask>>());
        REQUIRE(!quad.IsNull());
        const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
        const PhysicsBodyHandle box =
            scene.Add(cube, At(Vec3d(-300.0, -200.0, BoxHalf), Quatd::Identity(), Vec3d::One()), {},
                      BodyMotion::Dynamic);
        REQUIRE(!box.IsNull());
        for (int step = 0; step < SettleSteps; ++step) {
            REQUIRE(scene.scene->Step(StepSeconds));
        }

        scene.scene->SetBodyLinearVelocity(box, Vec3d(SlideSpeed, 0.0, 0.0), true);
        for (int step = 0; step < SlideSteps; ++step) {
            REQUIRE(scene.scene->Step(StepSeconds));
        }

        auto read = scene.scene->ReadKinematics(box);
        REQUIRE(read);
        speeds[masked ? 1 : 0] = read.Value().linearVelocity.x;
    }

    CHECK(speeds[0] == speeds[1]);
    CHECK(speeds[0] < 0.8 * SlideSpeed);
}

// FindCollisionUv를 부를 질의의 인자다.
QueryParams FaceQuery() noexcept {
    QueryParams params;
    params.traceComplex = true;
    params.returnFaceIndex = true;
    return params;
}

// 사각형 공간 (x, y)의 채널 1 UV와 채널 0 UV를 hit에서 찾은 값과 견준다(MakeUvs 설명).
void CheckHitUv(const physics::JoltPhysicsScene& scene, const HitResult& hit, double x,
                double y) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    auto mapped = scene.FindHitUv(hit, 1);
    auto flat = scene.FindHitUv(hit, 0);
    CHECK(mapped && flat);
    if (!mapped || !flat) {
        return;
    }

    const auto near = [](float value, double expected) noexcept {
        return math::Abs(value - static_cast<float>(expected)) <= Tolerance;
    };
    CHECK(near(mapped.Value().x, (x + QuadHalf) / (2.0 * QuadHalf)));
    CHECK(near(mapped.Value().y, (y + QuadHalf) / (2.0 * QuadHalf)));
    CHECK(near(flat.Value().x, 0.1) && near(flat.Value().y, 0.1));
}

// hit의 UV는 맞은 점의 UV다(14.11절). 회전·배율·거울상 배율·먼 원점, 쿠킹 형상만 있는 원소, weld한
// 자식에서도 같다. body가 움직인 뒤에도 맞은 점의 UV다.
TEST(PhysicsHitUv_MatchesTheHitPoint) {
    const Transform placements[] = {
        At(Vec3d::Zero(), Quatd::Identity(), Vec3d::One()),
        At(Vec3d(30.0, -40.0, 500.0), Tilted(), Vec3d(2.0, 0.5, 3.0)),
        At(Vec3d::Zero(), Tilted(), Vec3d(1.0, -2.0, 1.0)),
        At(Vec3d(1.0e7, -2.0e7, 5.0e6), Tilted(), Vec3d(1.0, 1.0, -1.0)),
    };
    for (const bool cooked : {false, true}) {
        if (!cooked && !RuntimeMeshes) {
            continue;
        }

        for (const Transform& placement : placements) {
            MaskScene scene;
            REQUIRE(scene.scene);
            const BodyShapeElement elements[] = {QuadElement(scene.allocator, cooked)};
            const PhysicsBodyHandle body = scene.Add(elements, placement, {});
            REQUIRE(!body.IsNull());
            BodyWeldDesc weld;
            weld.component = ObjectHandle{FakeRegistry, ChildTag, FakeGeneration};
            weld.actor = weld.component;
            weld.geometry = elements;
            weld.relative = At(Vec3d(0.0, 1000.0, 0.0), Quatd::Identity(), Vec3d(1.0, 1.0, 1.0));
            const bool uniform = placement.scale == Vec3d::One();
            REQUIRE(!uniform || scene.scene->WeldBody(body, weld));
            for (const Sample& sample : Samples) {
                const auto trace = [&](const Vec3d& shift, HitResult& hit) noexcept {
                    const Vec3d above(sample.x, sample.y, TraceReach);
                    const Vec3d below(sample.x, sample.y, -TraceReach);
                    auto traced =
                        scene.scene->TraceLine(placement.TransformPoint(above + shift),
                                               placement.TransformPoint(below + shift),
                                               QueryFilter::ByObjectTypes(MaskScene::AnyType),
                                               FaceQuery(), TraceMode::First, &hit, nullptr);
                    return traced && traced.Value();
                };
                HitResult hit;
                REQUIRE(trace(Vec3d::Zero(), hit));
                CHECK(hit.body == body);
                CheckHitUv(*scene.scene, hit, sample.x, sample.y);
                if (uniform) {
                    REQUIRE(trace(weld.relative.translation, hit));
                    CHECK(hit.component == weld.component && hit.body == body);
                    CheckHitUv(*scene.scene, hit, sample.x, sample.y);
                }
            }
        }
    }
}

// sweep은 닿은 점의 UV다. 답이 없는 hit는 이유마다 오류가 다르다.
TEST(PhysicsHitUv_SweepAndErrors) {
    MaskScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement box = BodyShapeElement::Box(Vec3d(10.0, 10.0, 10.0));
    box.center = Vec3d(-1000.0, 0.0, 0.0);
    BodyShapeElement bare = QuadElement(scene.allocator, !RuntimeMeshes, Vec3d(1000.0, 0.0, 0.0));
    bare.triangleUvs.Reset();
    const BodyShapeElement elements[] = {box, bare, QuadElement(scene.allocator, !RuntimeMeshes)};
    const PhysicsBodyHandle body = scene.Add(elements, Transform{}, {});
    REQUIRE(!body.IsNull());
    constexpr double Radius = 5.0;
    const auto sweep = [&](double height, HitResult& hit) noexcept {
        const Vec3d from(-50.0, -60.0, height);
        auto traced = scene.scene->TraceShape(from, from - Vec3d(0.0, 0.0, 2.0 * TraceReach),
                                              Quatd::Identity(), CollisionShape::Sphere(Radius),
                                              QueryFilter::ByObjectTypes(MaskScene::AnyType),
                                              FaceQuery(), TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    };
    HitResult touched;
    REQUIRE(sweep(TraceReach, touched));
    CheckHitUv(*scene.scene, touched, -50.0, -60.0);
    CHECK(scene.scene->FindHitUv(touched, UvChannels).Error() == ErrorCode::NotFound);

    HitResult inside;
    REQUIRE(sweep(0.5 * Radius, inside));
    CHECK(inside.startPenetrating);
    CheckHitUv(*scene.scene, inside, -50.0, -60.0);

    const auto line = [&](double x, const QueryParams& params) noexcept {
        HitResult hit;
        auto traced = scene.scene->TraceLine(Vec3d(x, 5.0, TraceReach), Vec3d(x, 5.0, -TraceReach),
                                             QueryFilter::ByObjectTypes(MaskScene::AnyType), params,
                                             TraceMode::First, &hit, nullptr);
        CHECK(traced && traced.Value());
        return scene.scene->FindHitUv(hit, 1);
    };
    // 상자, UV가 없는 메시, 삼각형 번호를 청하지 않은 질의다.
    CHECK(line(-1000.0, FaceQuery()).Error() == ErrorCode::InvalidArgument);
    CHECK(line(1000.0, FaceQuery()).Error() == ErrorCode::NotFound);
    QueryParams noFace = FaceQuery();
    noFace.returnFaceIndex = false;
    CHECK(line(0.0, noFace).Error() == ErrorCode::InvalidArgument);
    CHECK(line(0.0, FaceQuery()));

    scene.scene->DestroyBody(body);
    CHECK(scene.scene->FindHitUv(touched, 1).Error() == ErrorCode::StaleHandle);
}

} // namespace physics_material_mask_tests_file
