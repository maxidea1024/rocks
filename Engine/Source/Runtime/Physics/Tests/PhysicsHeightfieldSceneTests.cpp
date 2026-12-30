// Physics 모듈 PH13a–PH13c heightfield 장면 시험이다(Docs/Design/PhysicsModule 12.3절): 삼각형
// 열거(구멍·라이브러리가 늘린 표본 빼기, 나눠 받기·상자 거르기 — Rocks 수정), 구멍 옆 활성
// 모서리(Rocks 수정), 칸 슬롯 재질(전치), Clone이 구멍을 지킴, N = 3·최대, 칸 재질의 hit 재질·
// 접촉 마찰·테이블 밖 번호, 동적 삼각형 메시 body와의 쌍, 데이터 바꾸기(12.4절 PH13c). Rocks 형상
// 만들기(MakeJoltShape)로 만든 형상을 Jolt로 직접 보거나 장면(JoltPhysicsScene)에 둔다. Jolt를 직접
// 쓰므로 Monolithic 시험(EngineTests)에서만 돈다. Release 구성은 실행 중 heightfield를 만들지
// 않는다.
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltConversions.h"
#include "../Private/JoltLayers.h"
#include "../Private/JoltPhysicsScene.h"
#include "../Private/JoltRuntime.h"

#include <Base/InitializerList.h>
#include <Collision/BodyMaterial.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
// clang-format on

namespace physics_heightfield_scene_tests_file {

using namespace rocks;

namespace {

constexpr bool RuntimeHeightfields = ROCKS_BUILD_RELEASE == 0;
constexpr uint32 FieldSamples = 9;
constexpr double FieldSpacing = 100.0;
constexpr double HeightUnit = 1.0 / 128.0;
constexpr uint32 HoleFirstCell = 3;
constexpr uint32 HoleLastCell = 5;
constexpr double RayHeight = 100.0;
constexpr double ProbeRadius = 20.0;
// 구멍 가장자리 안쪽 거리와 표면 위 높이(cm — 구는 옆 칸 삼각형의 모서리와 겹친다).
constexpr double ProbeInset = 10.0;
constexpr double ProbeLift = 5.0;
constexpr uint32 SceneMaxBodies = 16;
constexpr uint32 SceneMaxBodyPairs = 64;
constexpr uint32 SceneMaxContacts = 64;
constexpr uint32 SceneTempBytes = 1024u * 1024u;
// 한 번에 받는 삼각형 수다(모든 시험 격자의 삼각형보다 많다 — 한 번에 다 받는다).
constexpr int TriangleBatch = 1024;
// 상자 거르기 시험의 Rocks 범위(cm — 블록 경계에 걸친다)다.
constexpr double PartialMin = 150.0;
constexpr double PartialMax = 550.0;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 재질 시험 격자: 행 y ≤ SlipperyLastRow는 슬롯 0(마찰 0·Min), ≤ GrippyLastRow는 슬롯 1(기본
// 마찰), 나머지는 테이블 밖 슬롯 OutOfTableSlot(부분 재질 — 마찰 0·Min)이다.
constexpr uint32 SlipperyLastRow = 2;
constexpr uint32 GrippyLastRow = 4;
constexpr uint8 OutOfTableSlot = 7;
constexpr uint32 SlipperyRow = 1;
constexpr uint32 GrippyRow = 3;
constexpr uint32 OutOfTableRow = 6;
// 미는 상자(반폭 cm)·처음 속도(cm/s)·정착·미는 step 수, 마찰 없는 속도 손실 허용치(cm/s)다.
constexpr double BoxHalf = 10.0;
constexpr double SlideSpeed = 500.0;
constexpr double SlideStartX = 150.0;
constexpr int SettleSteps = 10;
constexpr int SlideSteps = 30;
constexpr float StepSeconds = 1.0f / 60.0f;
constexpr double FrictionlessTolerance = 1.0;
// 동적 삼각형 메시 낙하: 반폭·처음 높이(cm)와 step 수다.
constexpr double FallingMeshHalf = 20.0;
constexpr double FallingMeshHeight = 50.0;
constexpr int FallSteps = 60;
// 데이터 바꾸기: 기울기(높이 단위/표본)와 올림(cm — 처음 격자의 최대 높이보다 높다), 높이 비교
// 허용 오차(cm — 같은 길로 만든 두 형상), 잠들 때까지 돌리는 step 수다.
constexpr uint32 ReplaceSlopeX = 300;
constexpr uint32 ReplaceSlopeY = 500;
constexpr double ReplaceRaise = 150.0;
constexpr double ReplaceTolerance = 1.0e-6;
constexpr double ReplaceHeightTolerance = 0.05;
constexpr double ReplaceTraceTop = 1000.0;
constexpr int SleepSteps = 180;

constexpr AssetId SlotAsset{Guid{0x4846534c4f540000ull, 1}};
constexpr AssetId GrippyAsset{Guid{0x4846534c4f540000ull, 2}};
constexpr AssetId PartAsset{Guid{0x4846534c4f540000ull, 3}};

Allocator& FieldAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 평평한 heightfield다. holes면 칸 [HoleFirstCell, HoleLastCell]²는 구멍, 아니고 slots면 칸 (x,
// y)의 재질 번호가 x + 10y다(비대칭 — 전치 오류를 드러낸다).
SharedPtr<HeightfieldData> MakeField(uint32 samples, bool holes, bool slots) noexcept {
    auto made = SharedPtr<HeightfieldData>::TryMake(FieldAllocator(), FieldAllocator());
    if (!made) {
        return {};
    }

    HeightfieldData& data = *made.Value();
    data.sampleCount = samples;
    data.sampleScale = Vec3d(FieldSpacing, FieldSpacing, HeightUnit);
    if (!data.heights.TryResize(static_cast<usize>(samples) * samples)) {
        return {};
    }

    for (uint16& height : data.heights) {
        height = static_cast<uint16>(HeightfieldZeroHeight);
    }

    if (holes || slots) {
        const uint32 cells = samples - 1;
        if (!data.cellMaterials.TryResize(static_cast<usize>(cells) * cells)) {
            return {};
        }

        for (uint32 y = 0; y < cells; ++y) {
            for (uint32 x = 0; x < cells; ++x) {
                const bool hole = holes && x >= HoleFirstCell && x <= HoleLastCell &&
                                  y >= HoleFirstCell && y <= HoleLastCell;
                data.cellMaterials[static_cast<usize>(y) * cells + x] =
                    hole ? HeightfieldHoleMaterial : static_cast<uint8>(slots ? x + 10 * y : 0);
            }
        }
    }

    return Move(made.Value());
}

// 재질 시험 격자다(행마다 슬롯 — SlipperyLastRow·GrippyLastRow·OutOfTableSlot).
SharedPtr<HeightfieldData> RowField() noexcept {
    SharedPtr<HeightfieldData> field = MakeField(FieldSamples, false, true);
    if (!field) {
        return {};
    }

    const uint32 cells = FieldSamples - 1;
    for (uint32 y = 0; y < cells; ++y) {
        const uint8 slot = y <= SlipperyLastRow ? 0 : y <= GrippyLastRow ? 1 : OutOfTableSlot;
        for (uint32 x = 0; x < cells; ++x) {
            field->cellMaterials[static_cast<usize>(y) * cells + x] = slot;
        }
    }

    return field;
}

JPH::RefConst<JPH::Shape> BuildShape(SharedPtr<HeightfieldData> data) noexcept {
    BodyShapeElement element = BodyShapeElement::Heightfield(Move(data));
    physics::ShapePart part;
    part.count = 1;
    part.relative = Transform::Identity();
    auto shape =
        physics::MakeJoltShape(Span<const BodyShapeElement>(&element, 1), BodyMotion::Static,
                               Span<const physics::ShapePart>(&part, 1), Vec3d::One(),
                               physics::BodyShapeOptions{}, nullptr);
    return shape ? shape.Value() : JPH::RefConst<JPH::Shape>();
}

// body 몫 ScaledShape 안의 heightfield다(감싸기는 삼각형을 열거하지 않는다 — 잎만). 감싸기가
// 아니면 null이다.
const JPH::Shape* InnerOf(const JPH::Shape& shape) noexcept {
    if (shape.GetSubType() != JPH::EShapeSubType::Scaled) {
        return nullptr;
    }

    return static_cast<const JPH::ScaledShape&>(shape).GetInnerShape();
}

// box(형상 공간 Jolt m)에 걸친 삼각형을 request개씩 받아 out에 모은다(정점 셋씩).
bool CollectTriangles(const JPH::Shape& wrapped, int request, const JPH::AABox& box,
                      Array<JPH::Float3>& out) noexcept {
    const JPH::Shape* shape = InnerOf(wrapped);
    if (shape == nullptr) {
        return false;
    }

    JPH::Shape::GetTrianglesContext context;
    shape->GetTrianglesStart(context, box, JPH::Vec3::sZero(), JPH::Quat::sIdentity(),
                             JPH::Vec3::sOne());
    SystemAllocator allocator;
    Array<JPH::Float3> batch(allocator);
    if (!batch.TryResize(static_cast<usize>(request) * 3)) {
        return false;
    }

    for (;;) {
        const int count = shape->GetTrianglesNext(context, request, batch.Data());
        if (count <= 0) {
            return true;
        }

        if (!out.TryAppend(Span<const JPH::Float3>(batch.Data(), static_cast<usize>(count) * 3))) {
            return false;
        }
    }
}

int CountTriangles(const JPH::Shape& wrapped, int request = TriangleBatch) noexcept {
    SystemAllocator allocator;
    Array<JPH::Float3> triangles(allocator);
    if (!CollectTriangles(wrapped, request, JPH::AABox::sBiggest(), triangles)) {
        return -1;
    }

    return static_cast<int>(triangles.Size() / 3);
}

// 한 번에 받은 삼각형 열과 최소 묶음씩 나눠 받은 열이 같은지다(빠짐·겹침이 없다).
bool SameWhenSplit(const JPH::Shape& shape, const JPH::AABox& box) noexcept {
    SystemAllocator allocator;
    Array<JPH::Float3> whole(allocator);
    Array<JPH::Float3> split(allocator);
    if (!CollectTriangles(shape, TriangleBatch, box, whole) ||
        !CollectTriangles(shape, JPH::Shape::cGetTrianglesMinTrianglesRequested, box, split) ||
        whole.IsEmpty() || whole.Size() != split.Size()) {
        return false;
    }

    for (usize index = 0; index < whole.Size(); ++index) {
        if (!(whole[index] == split[index])) {
            return false;
        }
    }

    return true;
}

// 형상 공간에서 (x, y) 위에서 아래로 쏜 ray다(Rocks cm).
bool CastDown(const JPH::Shape& shape, double x, double y, JPH::RayCastResult& hit) noexcept {
    const JPH::RayCast ray{physics::ToJoltDisplacement(Vec3d(x, y, RayHeight)),
                           physics::ToJoltDisplacement(Vec3d(0.0, 0.0, -2.0 * RayHeight))};
    hit = JPH::RayCastResult{};
    return shape.CastRay(ray, JPH::SubShapeIDCreator(), hit);
}

PhysicsSettings SceneSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = SceneMaxBodies;
    settings.maxBodyPairs = SceneMaxBodyPairs;
    settings.maxContactConstraints = SceneMaxContacts;
    settings.tempAllocatorBytes = SceneTempBytes;
    return settings;
}

const JPH::ObjectLayer StaticLayer = physics::MakeObjectLayer(
    0, physics::LayerMotion::Static,
    physics::LayerParticipationPhysics | physics::LayerParticipationQuery, 0);

// 구멍 칸 안쪽 at(Rocks cm, 구멍 가장자리 옆)의 구와 heightfield의 가장 깊은 접촉 축(Rocks 단위
// 벡터)이다. 접촉이 없으면 0이다.
Vec3d HoleEdgeContactAxis(double x, double y) noexcept {
    SystemAllocator allocator;
    auto created = physics::JoltPhysicsScene::Create(allocator, SceneSettings(), nullptr);
    if (!created) {
        return Vec3d::Zero();
    }

    const JPH::RefConst<JPH::Shape> field = BuildShape(MakeField(FieldSamples, true, false));
    if (field == nullptr) {
        return Vec3d::Zero();
    }

    JPH::PhysicsSystem& system = created.Value()->System();
    JPH::BodyCreationSettings settings(field.GetPtr(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(),
                                       JPH::EMotionType::Static, StaticLayer);
    const JPH::BodyID body =
        system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
    if (body.IsInvalid()) {
        return Vec3d::Zero();
    }

    JPH::SphereShape sphere(physics::ToJoltLength(ProbeRadius));
    sphere.SetEmbedded();
    const JPH::RMat44 transform =
        JPH::RMat44::sTranslation(physics::ToJoltPosition(Vec3d(x, y, ProbeLift)));
    JPH::CollideShapeSettings collide;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    system.GetNarrowPhaseQuery().CollideShape(&sphere, JPH::Vec3::sOne(), transform, collide,
                                              JPH::RVec3::sZero(), collector);
    float deepest = -1.0f;
    Vec3d axis = Vec3d::Zero();
    for (const JPH::CollideShapeResult& result : collector.mHits) {
        if (result.mPenetrationDepth > deepest && result.mPenetrationAxis.LengthSq() > 0.0f) {
            deepest = result.mPenetrationDepth;
            axis = physics::FromJoltNormal(result.mPenetrationAxis.Normalized());
        }
    }

    return axis;
}

// heightfield와 다른 body를 둔 장면이다(감쇠 없음 — 마찰만 속도를 줄인다).
struct FieldScene {
    FieldScene() noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, SceneSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
        }

        settings.linearDamping = 0.0f;
        settings.angularDamping = 0.0f;
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Vec3d& at, BodyMotion motion,
                          const BodyMaterial& material = BodyMaterial{},
                          Span<const BodyMaterial> triangleMaterials = {}) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        desc.material = material;
        desc.triangleMaterials = triangleMaterials;
        auto created = scene->CreateBody(desc);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    bool Steps(int count) noexcept {
        bool stepped = true;
        for (int index = 0; index < count; ++index) {
            stepped = stepped && scene->Step(StepSeconds).IsOk();
        }

        return stepped;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

BodyMaterial Slippery(AssetId asset) noexcept {
    BodyMaterial material;
    material.friction = 0.0;
    material.frictionCombineMode = CombineMode::Min;
    material.source = asset;
    return material;
}

BodyMaterial Grippy() noexcept {
    BodyMaterial material;
    material.source = GrippyAsset;
    return material;
}

// 재질 격자(RowField — 슬롯 테이블 {Slippery, Grippy}, 부분 재질 Slippery)를 둔다.
bool AddRowField(FieldScene& scene) noexcept {
    const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(RowField())};
    const BodyMaterial table[] = {Slippery(SlotAsset), Grippy()};
    return ground[0].heightfield &&
           !scene.Add(ground, Vec3d::Zero(), BodyMotion::Static, Slippery(PartAsset), table)
                .IsNull();
}

// 재질 격자 행 row 가운데의 상자를 +X로 SlideSpeed만큼 민 뒤의 수평 속도다(실패하면 −1).
double RowSlideSpeed(uint32 row) noexcept {
    FieldScene scene;
    if (!scene.scene || !AddRowField(scene)) {
        return -1.0;
    }

    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const PhysicsBodyHandle moving = scene.Add(
        cube, Vec3d(SlideStartX, (row + 0.5) * FieldSpacing, BoxHalf), BodyMotion::Dynamic);
    if (moving.IsNull() || !scene.Steps(SettleSteps)) {
        return -1.0;
    }

    scene.scene->SetBodyLinearVelocity(moving, Vec3d(SlideSpeed, 0.0, 0.0), true);
    if (!scene.Steps(SlideSteps)) {
        return -1.0;
    }

    auto read = scene.scene->ReadKinematics(moving);
    return read ? read.Value().linearVelocity.x : -1.0;
}

// 높이가 base(cm)에서 x·y로 다르게 기우는 격자다(비대칭 — 대각선 밖 탐침에서 전치 오류를
// 드러낸다). holes면 가운데 칸이 구멍이고, rows면 칸 재질이 RowField처럼 행마다 다르다(표본 수는
// FieldSamples).
SharedPtr<HeightfieldData> SlopedField(uint32 samples, double base, bool holes,
                                       bool rows = false) noexcept {
    SharedPtr<HeightfieldData> field = rows ? RowField() : MakeField(samples, holes, false);
    if (!field) {
        return {};
    }

    const uint32 origin = static_cast<uint32>(HeightfieldZeroHeight + base / HeightUnit);
    for (uint32 y = 0; y < samples; ++y) {
        for (uint32 x = 0; x < samples; ++x) {
            field->heights[static_cast<usize>(y) * samples + x] =
                static_cast<uint16>(origin + ReplaceSlopeX * x + ReplaceSlopeY * y);
        }
    }

    return field;
}

// 기운 격자의 (x, y)(표본 단위) 높이(cm)다(평면이라 칸 안 어디서나 선형이다).
double SlopedHeight(double base, double x, double y) noexcept {
    return base + (ReplaceSlopeX * x + ReplaceSlopeY * y) * HeightUnit;
}

// (x, y)에서 아래로 쏜 정적 body trace다(hit 재질을 싣는다).
bool TraceGround(const FieldScene& scene, double x, double y, bool complex,
                 HitResult& hit) noexcept {
    QueryParams params;
    params.traceComplex = complex;
    params.returnPhysicalMaterial = true;
    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    const Vec3d top(x, y, ReplaceTraceTop);
    auto traced = scene.scene->TraceLine(top, Vec3d(x, y, -ReplaceTraceTop), filter, params,
                                         TraceMode::First, &hit, nullptr);
    return traced && traced.Value();
}

// 두 장면의 지형을 칸마다 두 삼각형 안에서 쏜 ray로 견준다(맞음·높이·법선·칸 재질).
bool SameGround(const FieldScene& first, const FieldScene& second, uint32 samples) noexcept {
    for (uint32 y = 0; y + 1 < samples; ++y) {
        for (uint32 x = 0; x + 1 < samples; ++x) {
            for (const double inside : {0.25, 0.75}) {
                const double px = (x + inside) * FieldSpacing;
                const double py = (y + 1.0 - inside) * FieldSpacing;
                HitResult one;
                HitResult other;
                const bool hit = TraceGround(first, px, py, true, one);
                if (hit != TraceGround(second, px, py, true, other)) {
                    return false;
                }

                if (!hit) {
                    continue;
                }

                const bool same =
                    math::Abs(one.impactPoint.z - other.impactPoint.z) <= ReplaceTolerance &&
                    (one.impactNormal - other.impactNormal).Length() <= ReplaceTolerance &&
                    one.physicalMaterial == other.physicalMaterial;
                if (!same) {
                    return false;
                }
            }
        }
    }

    return true;
}

// heightfield 하나뿐인 정적 body를 둔다(슬롯 테이블 {Slippery, Grippy}, 부분 재질 Slippery — 칸 재질을
// hit 재질로 가른다).
PhysicsBodyHandle AddField(FieldScene& scene, SharedPtr<HeightfieldData> data) noexcept {
    const BodyShapeElement ground[] = {BodyShapeElement::Heightfield(Move(data))};
    const BodyMaterial table[] = {Slippery(SlotAsset), Grippy()};
    if (!ground[0].heightfield) {
        return {};
    }

    return scene.Add(ground, Vec3d::Zero(), BodyMotion::Static, Slippery(PartAsset), table);
}

} // namespace

// 삼각형 열거: 칸마다 둘, 구멍 칸은 빠진다. N = 2는 라이브러리가 표본을 늘려도 삼각형 둘이고 N =
// 3은 여덟이다. 최소 묶음씩 나눠 받아도 한 번에 받은 열과 같다(Rocks 수정 — 원본은 멈춘 잎 블록의
// 삼각형을 다시 낸다), 상자로 하위 블록을 걸러도 같다.
TEST(PhysicsHeightfield_TrianglesSkipHolesAndPadding) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    // 형상 만들기는 Jolt 수명 객체(할당 hook)가 있어야 한다.
    auto runtime = physics::JoltRuntimeLease::Acquire();
    REQUIRE(runtime);

    const JPH::RefConst<JPH::Shape> holed = BuildShape(MakeField(FieldSamples, true, false));
    REQUIRE(holed != nullptr);
    const int cells = static_cast<int>((FieldSamples - 1) * (FieldSamples - 1));
    const int holes =
        static_cast<int>((HoleLastCell - HoleFirstCell + 1) * (HoleLastCell - HoleFirstCell + 1));
    const JPH::RefConst<JPH::Shape> whole = BuildShape(MakeField(FieldSamples, false, false));
    REQUIRE(whole != nullptr);
    CHECK(CountTriangles(*whole) == 2 * cells);
    CHECK(CountTriangles(*holed) == 2 * (cells - holes));
    const int minimum = JPH::Shape::cGetTrianglesMinTrianglesRequested;
    CHECK(CountTriangles(*whole, minimum) == 2 * cells);
    CHECK(CountTriangles(*holed, minimum) == 2 * (cells - holes));
    CHECK(SameWhenSplit(*whole, JPH::AABox::sBiggest()));
    CHECK(SameWhenSplit(*holed, JPH::AABox::sBiggest()));
    const JPH::AABox partial = JPH::AABox::sFromTwoPoints(
        physics::ToJoltDisplacement(Vec3d(PartialMin, PartialMin, -RayHeight)),
        physics::ToJoltDisplacement(Vec3d(PartialMax, PartialMax, RayHeight)));
    CHECK(SameWhenSplit(*whole, partial));
    CHECK(SameWhenSplit(*holed, partial));

    const JPH::RefConst<JPH::Shape> smallest = BuildShape(MakeField(2, false, false));
    REQUIRE(smallest != nullptr);
    CHECK(CountTriangles(*smallest) == 2);
    const JPH::RefConst<JPH::Shape> three = BuildShape(MakeField(3, false, false));
    REQUIRE(three != nullptr);
    CHECK(CountTriangles(*three) == 8);
}

// 최대 크기(HeightfieldMaxSampleCount)도 만들고 먼 구석 칸이 맞는다.
TEST(PhysicsHeightfield_MaximumSize) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    auto runtime = physics::JoltRuntimeLease::Acquire();
    REQUIRE(runtime);
    const JPH::RefConst<JPH::Shape> field =
        BuildShape(MakeField(HeightfieldMaxSampleCount, false, false));
    REQUIRE(field != nullptr);
    const double far = (HeightfieldMaxSampleCount - 1.5) * FieldSpacing;
    JPH::RayCastResult hit;
    CHECK(CastDown(*field, far, far, hit));
    CHECK(CastDown(*field, 0.5 * FieldSpacing, far, hit));
    CHECK(!CastDown(*field, far + FieldSpacing, far, hit));
}

// 구멍 옆 모서리는 활성이다(Rocks 수정 — 평평해도 바깥 경계처럼): 구멍 가장자리 안쪽에 반쯤 걸친
// 구의 접촉 축이 옆 칸 모서리 쪽(수평에 가까움)이다. 모서리가 비활성이면 삼각형 법선(수직)으로
// 바뀐다. 네 가장자리 모두 본다(이웃 칸이 구멍 법선을 읽는 쪽과 구멍 칸 자신의 모서리 비트 쪽).
TEST(PhysicsHeightfield_HoleBorderEdgesActive) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    const double low = HoleFirstCell * FieldSpacing + ProbeInset;
    const double high = (HoleLastCell + 1) * FieldSpacing - ProbeInset;
    const double middle = (HoleFirstCell + HoleLastCell + 1) * 0.5 * FieldSpacing;
    for (const double x : {low, high}) {
        const Vec3d axis = HoleEdgeContactAxis(x, middle);
        REQUIRE(axis.Length() > 0.5);
        CHECK(math::Abs(axis.x) > math::Abs(axis.z));
        CHECK(math::Abs(axis.y) < 1.0e-3);
    }

    for (const double y : {low, high}) {
        const Vec3d axis = HoleEdgeContactAxis(middle, y);
        REQUIRE(axis.Length() > 0.5);
        CHECK(math::Abs(axis.y) > math::Abs(axis.z));
        CHECK(math::Abs(axis.x) < 1.0e-3);
    }
}

// 칸 슬롯 재질: hit 하위 형상의 슬롯이 Rocks 칸 (x, y)의 번호(x + 10y)다 — 전치를 틀리면 x·y가
// 바뀐다.
TEST(PhysicsHeightfield_CellSlots) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    // 형상 만들기는 Jolt 수명 객체(할당 hook)가 있어야 한다.
    auto runtime = physics::JoltRuntimeLease::Acquire();
    REQUIRE(runtime);

    const JPH::RefConst<JPH::Shape> field = BuildShape(MakeField(FieldSamples, false, true));
    REQUIRE(field != nullptr);
    struct Cell {
        uint32 x;
        uint32 y;
    };

    for (const Cell cell : {Cell{1, 4}, Cell{4, 1}, Cell{0, 0}, Cell{7, 6}}) {
        for (const double inside : {0.25, 0.75}) {
            JPH::RayCastResult hit;
            REQUIRE(CastDown(*field, (cell.x + inside) * FieldSpacing,
                             (cell.y + 1.0 - inside) * FieldSpacing, hit));
            uint16 slot = 0;
            REQUIRE(physics::TriangleSlotAt(*field, hit.mSubShapeID2, slot));
            CHECK(slot == cell.x + 10 * cell.y);
        }
    }
}

// Clone이 구멍을 지킨다(Rocks 수정): 복제한 안쪽 형상에서도 구멍 칸 ray가 지나간다. 구멍이 없는
// 격자는 구멍 번호를 달지 않는다(빠른 길).
TEST(PhysicsHeightfield_CloneKeepsHoles) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    // 형상 만들기는 Jolt 수명 객체(할당 hook)가 있어야 한다.
    auto runtime = physics::JoltRuntimeLease::Acquire();
    REQUIRE(runtime);

    const JPH::RefConst<JPH::Shape> field = BuildShape(MakeField(FieldSamples, true, false));
    REQUIRE(field != nullptr);
    const JPH::Shape* wrapped = InnerOf(*field);
    REQUIRE(wrapped != nullptr && wrapped->GetSubType() == JPH::EShapeSubType::HeightField);
    const auto* inner = static_cast<const JPH::HeightFieldShape*>(wrapped);
    CHECK(inner->GetHoleMaterialIndex() == HeightfieldHoleMaterial);
    const JPH::Ref<JPH::HeightFieldShape> copy = inner->Clone();
    CHECK(copy->GetHoleMaterialIndex() == HeightfieldHoleMaterial);
    const double middle = (HoleFirstCell + HoleLastCell + 1) * 0.5 * FieldSpacing;
    JPH::RayCastResult hit;
    CHECK(!CastDown(*copy, middle, middle, hit));
    CHECK(CastDown(*copy, 0.5 * FieldSpacing, 0.5 * FieldSpacing, hit));

    const JPH::RefConst<JPH::Shape> plain = BuildShape(MakeField(FieldSamples, false, true));
    REQUIRE(plain != nullptr);
    const JPH::Shape* plainInner = InnerOf(*plain);
    REQUIRE(plainInner != nullptr && plainInner->GetSubType() == JPH::EShapeSubType::HeightField);
    CHECK(static_cast<const JPH::HeightFieldShape*>(plainInner)->GetHoleMaterialIndex() ==
          JPH::HeightFieldShapeConstants::cNoHoleMaterialIndex);
}

// 칸 재질 hit(PH13b — UE face 재질): complex trace가 맞은 칸의 슬롯 재질을 싣고, 테이블 밖 번호는 부분
// 재질이다(PartMaterialAt).
TEST(PhysicsHeightfield_CellHitMaterials) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    REQUIRE(AddRowField(scene));
    struct Row {
        uint32 row;
        AssetId material;
    };

    QueryParams params;
    params.traceComplex = true;
    params.returnPhysicalMaterial = true;
    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    for (const Row item : {Row{SlipperyRow, SlotAsset}, Row{GrippyRow, GrippyAsset},
                           Row{OutOfTableRow, PartAsset}}) {
        const Vec3d above(2.5 * FieldSpacing, (item.row + 0.5) * FieldSpacing, RayHeight);
        HitResult hit;
        auto traced = scene.scene->TraceLine(above, above - Vec3d(0.0, 0.0, 2.0 * RayHeight),
                                             filter, params, TraceMode::First, &hit, nullptr);
        REQUIRE(traced && traced.Value());
        CHECK(hit.physicalMaterial == item.material);
    }
}

// 칸 재질 접촉 마찰(PH13b): 슬롯 0 행(마찰 0·Min)과 테이블 밖 번호 행(부분 재질 — 마찰 0·Min)에서는
// 미끄러지고, 슬롯 1 행(기본)에서는 감속한다.
TEST(PhysicsHeightfield_CellContactFriction) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    const double slippery = RowSlideSpeed(SlipperyRow);
    const double grippy = RowSlideSpeed(GrippyRow);
    const double outOfTable = RowSlideSpeed(OutOfTableRow);
    CHECK(math::Abs(slippery - SlideSpeed) <= FrictionlessTolerance);
    CHECK(grippy >= 0.0 && grippy < SlideSpeed - FrictionlessTolerance);
    CHECK(math::Abs(outOfTable - SlideSpeed) <= FrictionlessTolerance);
}

// 동적 body의 삼각형 메시는 heightfield와 접촉하지 않는다(Jolt에 그 쌍의 충돌 함수가 없다 — UE
// Chaos도 trimesh와 heightfield 사이가 없다): 지형 위에 떨어뜨린 메시 body가 멈추지 않고 지나간다.
TEST(PhysicsHeightfield_DynamicMeshPassesThrough) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ground[] = {
        BodyShapeElement::Heightfield(MakeField(FieldSamples, false, false))};
    REQUIRE(!scene.Add(ground, Vec3d::Zero(), BodyMotion::Static).IsNull());

    auto mesh = SharedPtr<TriangleMeshData>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(mesh);
    TriangleMeshData& data = *mesh.Value();
    for (const Vec3d corner : {Vec3d(-FallingMeshHalf, -FallingMeshHalf, 0.0),
                               Vec3d(FallingMeshHalf, -FallingMeshHalf, 0.0),
                               Vec3d(FallingMeshHalf, FallingMeshHalf, 0.0),
                               Vec3d(-FallingMeshHalf, FallingMeshHalf, 0.0)}) {
        REQUIRE(data.vertices.TryPushBack(corner));
    }

    for (const uint32 index : {0u, 1u, 2u, 0u, 2u, 3u}) {
        REQUIRE(data.indices.TryPushBack(index));
    }

    const BodyShapeElement falling[] = {BodyShapeElement::TriangleMesh(Move(mesh.Value()))};
    const double middle = 0.5 * (FieldSamples - 1) * FieldSpacing;
    const PhysicsBodyHandle body =
        scene.Add(falling, Vec3d(middle, middle, FallingMeshHeight), BodyMotion::Dynamic);
    REQUIRE(!body.IsNull());
    REQUIRE(scene.Steps(FallSteps));
    auto read = scene.scene->ReadKinematics(body);
    REQUIRE(read);
    CHECK(read.Value().location.z < -FallingMeshHalf);
}

// 데이터 바꾸기(PH13c): 처음 최대 높이보다 높은 새 격자로 바꾼 뒤의 질의가 새로 만든 body와 같다.
// 구멍이 없던 격자에 구멍을 더하기·칸 재질 바꾸기·표본 수 바꾸기·되돌리기도 같다.
TEST(PhysicsHeightfield_ReplaceMatchesRebuilt) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene edited;
    REQUIRE(edited.scene);
    const PhysicsBodyHandle body = AddField(edited, SlopedField(FieldSamples, 0.0, false));
    REQUIRE(!body.IsNull());
    struct Step {
        uint32 samples;
        double base;
        bool holes;
        bool rows;
    };

    // 대각선 밖 탐침(칸 (2, GrippyRow))이다 — 전치하면 높이가 다르다.
    const double probeX = 2.0;
    const double probeY = GrippyRow + 0.25;
    for (const Step step :
         {Step{FieldSamples, ReplaceRaise, false, false},
          Step{FieldSamples, -ReplaceRaise, true, false}, Step{FieldSamples, 0.0, false, true},
          Step{FieldSamples - 4, 0.0, false, false}, Step{FieldSamples, 0.0, false, false}}) {
        REQUIRE(edited.scene->ReplaceHeightfield(
            body, {}, 0, SlopedField(step.samples, step.base, step.holes, step.rows)));
        FieldScene rebuilt;
        REQUIRE(rebuilt.scene);
        const PhysicsBodyHandle fresh =
            AddField(rebuilt, SlopedField(step.samples, step.base, step.holes, step.rows));
        REQUIRE(!fresh.IsNull());
        CHECK(SameGround(edited, rebuilt, FieldSamples));

        // 높이·칸 재질이 정말 새 값이다(두 장면이 함께 틀린 경우를 가른다).
        HitResult hit;
        REQUIRE(TraceGround(edited, probeX * FieldSpacing, probeY * FieldSpacing, true, hit));
        CHECK(math::Abs(hit.impactPoint.z - SlopedHeight(step.base, probeX, probeY)) <=
              ReplaceHeightTolerance);
        CHECK(hit.physicalMaterial == (step.rows ? GrippyAsset : SlotAsset));
    }
}

// 원소 둘(복잡 전용·단순 전용 — 지형의 단순 충돌 mip) 가운데 하나만 바꾼다: compound 경계가 새
// 높이를 따르고(낡은 경계면 ray가 빗나간다) 다른 원소는 그대로다. 바꾼 데이터는 body scale을 바꿔
// 형상을 다시 만들어도 남는다.
TEST(PhysicsHeightfield_ReplaceCompoundElement) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement ground[] = {
        BodyShapeElement::Heightfield(MakeField(FieldSamples, false, false)),
        BodyShapeElement::Heightfield(MakeField(FieldSamples, false, false))};
    ground[0].simpleQuery = false;
    ground[1].complexQuery = false;
    const PhysicsBodyHandle body = scene.Add(ground, Vec3d::Zero(), BodyMotion::Static);
    REQUIRE(!body.IsNull());

    // 대각선 밖 탐침이다(전치하면 높이가 다르다).
    const double probeX = 2.5;
    const double probeY = 1.25;
    const auto height = [&](bool complex) noexcept {
        HitResult hit;
        const bool found =
            TraceGround(scene, probeX * FieldSpacing, probeY * FieldSpacing, complex, hit);
        return found ? hit.impactPoint.z : -ReplaceTraceTop;
    };

    const double raised = SlopedHeight(ReplaceRaise, probeX, probeY);
    REQUIRE(scene.scene->ReplaceHeightfield(body, {}, 1,
                                            SlopedField(FieldSamples, ReplaceRaise, false)));
    CHECK(math::Abs(height(false) - raised) <= ReplaceHeightTolerance);
    CHECK(math::Abs(height(true)) <= ReplaceHeightTolerance);

    REQUIRE(scene.scene->ReplaceHeightfield(body, {}, 0,
                                            SlopedField(FieldSamples, ReplaceRaise, false)));
    CHECK(math::Abs(height(true) - raised) <= ReplaceHeightTolerance);

    // Z만 두 배로 한다.
    Transform scaled = Transform::Identity();
    scaled.scale = Vec3d(1.0, 1.0, 2.0);
    scene.scene->SetBodyTransform(body, scaled, TeleportMode::None);
    CHECK(math::Abs(height(true) - 2.0 * raised) <= 2.0 * ReplaceHeightTolerance);
    CHECK(math::Abs(height(false) - 2.0 * raised) <= 2.0 * ReplaceHeightTolerance);
}

// weld한 부분의 heightfield는 부분 컴포넌트로 고르고 루트는 그대로다. 부분 원소 번호는 그 부분
// 안에서 센다. 루트를 바꾼 뒤 weld로 형상을 다시 만들어도 새 데이터가 남는다.
TEST(PhysicsHeightfield_ReplaceWeldedPart) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle body = AddField(scene, MakeField(FieldSamples, false, false));
    REQUIRE(!body.IsNull());
    const BodyShapeElement childGround[] = {
        BodyShapeElement::Heightfield(MakeField(FieldSamples, false, false))};
    const double childX = FieldSamples * FieldSpacing;
    BodyWeldDesc child;
    child.component = ObjectHandle{FakeRegistry, ++scene.tags, FakeGeneration};
    child.actor = child.component;
    child.geometry = childGround;
    child.relative.translation = Vec3d(childX, 0.0, 0.0);
    REQUIRE(scene.scene->WeldBody(body, child));

    REQUIRE(scene.scene->ReplaceHeightfield(body, child.component, 0,
                                            SlopedField(FieldSamples, ReplaceRaise, false)));
    HitResult hit;
    REQUIRE(TraceGround(scene, childX + FieldSpacing, FieldSpacing, true, hit));
    CHECK(hit.impactPoint.z > ReplaceRaise);
    REQUIRE(TraceGround(scene, FieldSpacing, FieldSpacing, true, hit));
    CHECK(math::Abs(hit.impactPoint.z) <= ReplaceHeightTolerance);
    CHECK(scene.scene
              ->ReplaceHeightfield(body, child.component, 1,
                                   SlopedField(FieldSamples, ReplaceRaise, false))
              .Error() == ErrorCode::InvalidArgument);

    // weld 다시 하기는 장면 원소 값으로 형상을 다시 만든다(바꾼 루트 데이터가 남는다).
    REQUIRE(scene.scene->ReplaceHeightfield(body, {}, 0,
                                            SlopedField(FieldSamples, -ReplaceRaise, false)));
    REQUIRE(scene.scene->WeldBody(body, child));
    REQUIRE(TraceGround(scene, 2.0 * FieldSpacing, FieldSpacing, true, hit));
    CHECK(math::Abs(hit.impactPoint.z - SlopedHeight(-ReplaceRaise, 2.0, 1.0)) <=
          ReplaceHeightTolerance);
}

// 위에서 잠든 body는 깨우지 않고(UE EditHeights와 같다), 깨우면 새 접촉을 쓴다 — 구멍을 더한 자리의
// 상자가 떨어진다.
TEST(PhysicsHeightfield_ReplaceKeepsSleepers) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    const PhysicsBodyHandle ground = AddField(scene, MakeField(FieldSamples, false, false));
    REQUIRE(!ground.IsNull());
    const BodyShapeElement cube[] = {BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const double middle = (HoleFirstCell + HoleLastCell + 1) * 0.5 * FieldSpacing;
    const PhysicsBodyHandle box =
        scene.Add(cube, Vec3d(middle, middle, BoxHalf), BodyMotion::Dynamic);
    REQUIRE(!box.IsNull() && scene.Steps(SleepSteps));
    auto resting = scene.scene->ReadKinematics(box);
    REQUIRE(resting && !resting.Value().awake);

    REQUIRE(scene.scene->ReplaceHeightfield(ground, {}, 0, MakeField(FieldSamples, true, false)));
    REQUIRE(scene.Steps(SettleSteps));
    auto asleep = scene.scene->ReadKinematics(box);
    REQUIRE(asleep);
    CHECK(!asleep.Value().awake);
    CHECK(asleep.Value().location.z == resting.Value().location.z);

    scene.scene->SetBodyLinearVelocity(box, Vec3d(0.0, 0.0, -1.0), true);
    REQUIRE(scene.Steps(FallSteps));
    auto fallen = scene.scene->ReadKinematics(box);
    REQUIRE(fallen);
    CHECK(fallen.Value().location.z < -BoxHalf);
}

// 오류는 이전 형상·데이터를 둔다: 옛 handle·없는 부분(StaleHandle), 범위 밖 원소·다른 종류·data
// 없음·잘못된 data(InvalidArgument). 실패 뒤 scale을 바꿔 원소 값으로 형상을 다시 만들어도
// 같다(원소 데이터가 그대로다). 쿠킹 형상만 가진 원소는 PhysicsHeightfieldCookTests.cpp가 본다.
TEST(PhysicsHeightfield_ReplaceErrorsKeepShape) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement ground[] = {
        BodyShapeElement::Heightfield(SlopedField(FieldSamples, 0.0, false)),
        BodyShapeElement::Box(Vec3d(BoxHalf, BoxHalf, BoxHalf))};
    const PhysicsBodyHandle body = scene.Add(ground, Vec3d::Zero(), BodyMotion::Static);
    REQUIRE(!body.IsNull());
    const auto replace = [&](PhysicsBodyHandle target, ObjectHandle part, usize element,
                             SharedPtr<HeightfieldData> data) noexcept {
        return scene.scene->ReplaceHeightfield(target, part, element, Move(data));
    };
    const auto good = []() noexcept { return SlopedField(FieldSamples, ReplaceRaise, false); };

    PhysicsBodyHandle stale = body;
    ++stale.generation;
    CHECK(replace(stale, {}, 0, good()).Error() == ErrorCode::StaleHandle);
    CHECK(replace(PhysicsBodyHandle{}, {}, 0, good()).Error() == ErrorCode::StaleHandle);
    const ObjectHandle stranger{FakeRegistry, scene.tags + 1, FakeGeneration};
    CHECK(replace(body, stranger, 0, good()).Error() == ErrorCode::StaleHandle);
    CHECK(replace(body, {}, 1, good()).Error() == ErrorCode::InvalidArgument);
    CHECK(replace(body, {}, 2, good()).Error() == ErrorCode::InvalidArgument);
    CHECK(replace(body, {}, 0, {}).Error() == ErrorCode::InvalidArgument);

    SharedPtr<HeightfieldData> shortHeights = good();
    REQUIRE(shortHeights);
    REQUIRE(shortHeights->heights.TryPopBack());
    CHECK(replace(body, {}, 0, Move(shortHeights)).Error() == ErrorCode::InvalidArgument);
    SharedPtr<HeightfieldData> flatScale = good();
    REQUIRE(flatScale);
    flatScale->sampleScale.z = 0.0;
    CHECK(replace(body, {}, 0, Move(flatScale)).Error() == ErrorCode::InvalidArgument);

    FieldScene untouched;
    REQUIRE(untouched.scene);
    const PhysicsBodyHandle untouchedBody =
        untouched.Add(ground, Vec3d::Zero(), BodyMotion::Static);
    REQUIRE(!untouchedBody.IsNull());
    CHECK(SameGround(scene, untouched, FieldSamples));

    // Z만 두 배로 해 두 body 모두 원소 값으로 형상을 다시 만든다.
    Transform scaled = Transform::Identity();
    scaled.scale = Vec3d(1.0, 1.0, 2.0);
    scene.scene->SetBodyTransform(body, scaled, TeleportMode::None);
    untouched.scene->SetBodyTransform(untouchedBody, scaled, TeleportMode::None);
    CHECK(SameGround(scene, untouched, FieldSamples));

    // 실패 뒤에도 바꿀 수 있다.
    REQUIRE(replace(body, {}, 0, good()));
    CHECK(!SameGround(scene, untouched, FieldSamples));
}

} // namespace physics_heightfield_scene_tests_file
