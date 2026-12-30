#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>

#include "EnginePlumePortRandomReference.h"
#include "EnginePlumePortVmReference.h"
#include "EnginePlumeSkeletalMeshScene.h"

// PU8g4b SkeletalMesh 뼈·소켓·bounds 함수 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "함수 golden" — 기준 식은 9.21.6절 뜻을
// double로 옮긴 것, PUD358): 기준 pose(가상 뼈 component 공간)·공유 skinning 지금·이전,
// 로컬·WS·Interpolated, WS 크기 성분 곱, 속도(Lerp 안 함), 소켓 번호 B + s, 범위 밖·메시 없음(크기
// 0), 필터 뼈·제외 뼈, 소켓 수·At·Transform, SocketOrBone, 난수 차례와 분포, bounds 다섯 값. 고친
// UE 자리(PUD368)는 UE 식 값과 다름도 단언한다.
namespace engine_plume_skeletal_mesh_bone_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_port_vm_test;
using namespace rocks::engine_plume_skeletal_mesh_test;
namespace names = rocks::skeletal_mesh_port;

constexpr int32 Rows = 64;
constexpr int32 DistributionRows = 10000;
// χ² 문턱값(p = 0.001)이다 — 자유도 4.
constexpr double ChiSquare4 = 18.467;
// 출력 칸: Position 0, Rotation 3, Scale 7, Velocity 10(GetSkinnedBoneData).
constexpr uint32 PositionSlot = 0;
constexpr uint32 RotationSlot = 3;
constexpr uint32 ScaleSlot = 7;
constexpr uint32 VelocitySlot = 10;

uint32 I(int32 value) noexcept {
    return static_cast<uint32>(value);
}

uint32 F(float value) noexcept {
    return FloatBits(value);
}

Transform PreviousTransform() noexcept {
    return Transform(Quatd::Identity(), Vec3d(4.0, 5.0, 6.0), Vec3d(1.0, 1.0, 1.0));
}

Transform CurrentTransform() noexcept {
    return Transform(SceneTurn(), Vec3d(10.0, 20.0, 30.0), Vec3d(2.0, 1.0, 1.0));
}

// 기준 값 하나다(double).
struct RefValue {
    Vec3d translation;
    Quatd rotation;
    Vec3d scale = Vec3d(1.0, 1.0, 1.0);
};

Vec3d Times(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

// local × parent(음수 scale 없음 — 9.21.6절 소켓 값, UE FTransform 곱).
RefValue Compose(const RefValue& local, const RefValue& parent) noexcept {
    return RefValue{parent.rotation.RotateVector(Times(parent.scale, local.translation)) +
                        parent.translation,
                    parent.rotation * local.rotation, Times(local.scale, parent.scale)};
}

// 기준 component pose다(가상 뼈 = leg의 component 값 — 9.21.5절 뼈 목록).
RefValue ReferenceComponent(int32 bone) noexcept {
    if (bone == BoneVirtual) {
        return ReferenceComponent(BoneLeg);
    }

    const SceneBoneDesc& desc = SceneBones[bone];
    const RefValue local{Vec3d(desc.translation[0], desc.translation[1], desc.translation[2]),
                         desc.turn ? SceneTurn() : Quatd::Identity(),
                         Vec3d(desc.scale[0], desc.scale[1], desc.scale[2])};
    return desc.parent < 0 ? local : Compose(local, ReferenceComponent(desc.parent));
}

// grip 소켓 local(arm_l 기준)이다.
RefValue GripLocal() noexcept {
    return RefValue{Vec3d(1.0, 0.0, 0.0), SceneTurn(), Vec3d(2.0, 1.0, 1.0)};
}

RefValue HatLocal() noexcept {
    return RefValue{Vec3d(0.0, 0.0, 20.0), Quatd::Identity(), Vec3d(1.0, 1.0, 1.0)};
}

// float로 둔 값(포트가 읽는 값)의 double 값이다.
RefValue Rounded(const RefValue& value) noexcept {
    const Vec3 t(value.translation);
    const Quat r(value.rotation);
    const Vec3 s(value.scale);
    return RefValue{Vec3d(t), Quatd(r), Vec3d(s)};
}

Transform3f ToFloat(const RefValue& value) noexcept {
    return Transform3f(Quat(value.rotation), Vec3(value.translation), Vec3(value.scale));
}

// 공유 skinning 이전 pose = 기준 component, 지금 pose = 이동 (1, 2, 3) × (번호 + 1), arm_l은 Z
// 90°를 더 돈다.
RefValue PosePrevious(int32 bone) noexcept {
    return Rounded(ReferenceComponent(bone));
}

RefValue PoseCurrent(int32 bone) noexcept {
    RefValue value = ReferenceComponent(bone);
    const double step = static_cast<double>(bone + 1);
    value.translation = value.translation + Vec3d(1.0 * step, 2.0 * step, 3.0 * step);
    if (bone == BoneArmL) {
        value.rotation = SceneTurn() * value.rotation;
    }

    return Rounded(value);
}

bool UsePose(SkeletalMeshSceneState& scene) noexcept {
    Transform3f previous[SceneBoneCount];
    Transform3f current[SceneBoneCount];
    for (int32 bone = 0; bone < SceneBoneCount; ++bone) {
        previous[bone] = ToFloat(PosePrevious(bone));
        current[bone] = ToFloat(PoseCurrent(bone));
    }

    return scene.UseSkinning(Span<const Transform3f>(previous, SceneBoneCount),
                             Span<const Transform3f>(current, SceneBoneCount));
}

// WS 값이다: 위치 = 점 변환, 회전 = 변환 회전 × q, 크기 = 크기 ⊙ 변환 scale(9.21.6절 "크기").
RefValue World(const Transform& transform, const RefValue& value) noexcept {
    return RefValue{RefPoint(transform, value.translation), transform.rotation * value.rotation,
                    Times(value.scale, transform.scale)};
}

bool VecNear(const PortVmResult& result, int32 row, uint32 first, const Vec3d& expected) noexcept {
    const double values[] = {expected.x, expected.y, expected.z};
    return RowNear(result, row, first, values, 3);
}

// 회전은 부호까지 따지지 않는다(q와 −q는 같은 회전).
bool QuatNear(const PortVmResult& result, int32 row, uint32 first, const Quatd& expected) noexcept {
    const double values[] = {expected.x, expected.y, expected.z, expected.w};
    const double negated[] = {-expected.x, -expected.y, -expected.z, -expected.w};
    return RowNear(result, row, first, values, 4) || RowNear(result, row, first, negated, 4);
}

bool BoneNear(const PortVmResult& result, int32 row, const RefValue& value,
              const Vec3d& velocity) noexcept {
    return VecNear(result, row, PositionSlot, value.translation) &&
           QuatNear(result, row, RotationSlot, value.rotation) &&
           VecNear(result, row, ScaleSlot, value.scale) &&
           VecNear(result, row, VelocitySlot, velocity);
}

Vec3d Velocity(const Vec3d& current, const Vec3d& previous) noexcept {
    const double inverse = 1.0 / SceneDeltaSeconds;
    return Vec3d((current.x - previous.x) * inverse, (current.y - previous.y) * inverse,
                 (current.z - previous.z) * inverse);
}

Array<uint32> Ints(std::initializer_list<int32> values) noexcept {
    Array<uint32> out(SceneAllocator());
    for (const int32 value : values) {
        plume_hand_test::Need(out.TryPushBack(I(value)).IsOk(), "bone test inputs ran out");
    }

    return out;
}

// 수·유효·부모: B = 6(가상 뼈 포함), 가상 뼈 부모 = spine.
TEST(EnginePlumeSkeletalMeshBones_Counts) {
    SkeletalMeshScene mesh;
    SkeletalMeshSceneState scene(mesh);
    REQUIRE(scene.ready);
    const PortVmResult count = scene.Run(names::GetBoneCount, {});
    REQUIRE(count.ran);
    CHECK(count.Int(0, 0) == SceneBoneCount);

    const Array<uint32> valid = Ints({-1, 0, 5, 6});
    const PortVmResult validity = scene.Run(names::IsValidBone, valid.View(), 4);
    REQUIRE(validity.ran);
    CHECK(validity.Int(0, 0) == 0);
    CHECK(validity.Int(1, 0) == PortVmTrue);
    CHECK(validity.Int(2, 0) == PortVmTrue);
    CHECK(validity.Int(3, 0) == 0);

    const Array<uint32> parents = Ints({-1, 0, 1, 2, 5, 6});
    const PortVmResult parent = scene.Run(names::GetParentBone, parents.View(), 6);
    REQUIRE(parent.ran);
    const int32 expected[] = {-1, -1, 0, 1, 1, -1};
    for (int32 row = 0; row < 6; ++row) {
        CHECK(parent.Int(row, 0) == expected[row]);
    }
}

// 공유 skinning이 없으면(None과 같은 값) 기준 component pose다: 가상 뼈는 component 공간(leg와
// 같은 값 — UE local 값 (0, 0, −20)과 다름, PUD368 (p)), 이전 = 지금이라 속도 0.
TEST(EnginePlumeSkeletalMeshBones_ReferencePose) {
    SkeletalMeshScene mesh;
    SkeletalMeshSceneState scene(mesh);
    REQUIRE(scene.ready);
    const Array<uint32> bones =
        Ints({BoneRoot, BoneSpine, BoneArmL, BoneArmR, BoneLeg, BoneVirtual});
    const PortVmResult local = scene.Run(names::GetSkinnedBoneData, bones.View(), SceneBoneCount);
    REQUIRE(local.ran);
    for (int32 bone = 0; bone < SceneBoneCount; ++bone) {
        CHECK(BoneNear(local, bone, ReferenceComponent(bone), Vec3d::Zero()));
    }

    CHECK(!VecNear(local, BoneVirtual, PositionSlot, Vec3d(0.0, 0.0, -20.0)));
}

// 공유 skinning 지금·이전: 로컬은 component 값, WS는 위치 점 변환·회전 곱·크기 성분 곱(UE
// TransformNotUnitVector 값 (−1, 2, 1)과 다름 — PUD368 (z)), 속도 = (지금 − 이전) / dt.
TEST(EnginePlumeSkeletalMeshBones_Skinned) {
    SkeletalMeshScene mesh;
    SkeletalMeshSceneState scene(mesh);
    REQUIRE((scene.ready && UsePose(scene)));
    scene.SetTransforms(PreviousTransform(), CurrentTransform());
    const Array<uint32> bones =
        Ints({BoneRoot, BoneSpine, BoneArmL, BoneArmR, BoneLeg, BoneVirtual});
    const PortVmResult local = scene.Run(names::GetSkinnedBoneData, bones.View(), SceneBoneCount);
    const PortVmResult world = scene.Run(names::GetSkinnedBoneDataWS, bones.View(), SceneBoneCount);
    REQUIRE((local.ran && world.ran));
    for (int32 bone = 0; bone < SceneBoneCount; ++bone) {
        const RefValue now = PoseCurrent(bone);
        const RefValue before = PosePrevious(bone);
        CHECK(BoneNear(local, bone, now, Velocity(now.translation, before.translation)));
        const RefValue worldNow = World(CurrentTransform(), now);
        const RefValue worldBefore = World(PreviousTransform(), before);
        CHECK(BoneNear(world, bone, worldNow,
                       Velocity(worldNow.translation, worldBefore.translation)));
    }

    CHECK(VecNear(world, BoneSpine, ScaleSlot, Vec3d(2.0, 1.0, 1.0)));
    CHECK(!VecNear(world, BoneSpine, ScaleSlot, Vec3d(-1.0, 2.0, 1.0)));
}

// Interpolated: 위치·크기 Lerp, 회전 Slerp, 속도는 Lerp하지 않은 지금·이전(UE t배와 다름 — PUD368
// (j)). dt 0이면 속도 0(UE inf — PUD368 (i)).
TEST(EnginePlumeSkeletalMeshBones_Interpolated) {
    SkeletalMeshScene mesh;
    SkeletalMeshSceneState scene(mesh);
    REQUIRE((scene.ready && UsePose(scene)));
    scene.SetTransforms(PreviousTransform(), CurrentTransform());
    constexpr float T = 0.25f;
    const uint32 inputs[] = {I(BoneArmL), F(T), I(BoneLeg), F(T)};
    const PortVmResult world =
        scene.Run(names::GetSkinnedBoneDataWSInterpolated, Span<const uint32>(inputs), 2);
    const PortVmResult local =
        scene.Run(names::GetSkinnedBoneDataInterpolated, Span<const uint32>(inputs), 2);
    REQUIRE((world.ran && local.ran));
    const int32 bones[] = {BoneArmL, BoneLeg};
    for (int32 row = 0; row < 2; ++row) {
        const RefValue now = World(CurrentTransform(), PoseCurrent(bones[row]));
        const RefValue before = World(PreviousTransform(), PosePrevious(bones[row]));
        const RefValue expected{RefLerp(before.translation, now.translation, T),
                                Slerp(before.rotation, now.rotation, static_cast<double>(T)),
                                RefLerp(before.scale, now.scale, T)};
        const Vec3d velocity = Velocity(now.translation, before.translation);
        CHECK(BoneNear(world, row, expected, velocity));
        const Vec3d lerped = Velocity(expected.translation, before.translation);
        CHECK(!VecNear(world, row, VelocitySlot, lerped));

        const RefValue localNow = PoseCurrent(bones[row]);
        const RefValue localBefore = PosePrevious(bones[row]);
        CHECK(VecNear(local, row, PositionSlot,
                      RefLerp(localBefore.translation, localNow.translation, T)));
    }

    scene.state.frameDeltaSeconds = 0.0f;
    const PortVmResult still =
        scene.Run(names::GetSkinnedBoneDataWSInterpolated, Span<const uint32>(inputs), 2);
    REQUIRE(still.ran);
    CHECK(VecNear(still, 0, VelocitySlot, Vec3d::Zero()));
}

// 번호 b ≥ B는 소켓 b − B, 범위 밖·음수는 위치 = handler(0)·단위 회전·크기 0.
TEST(EnginePlumeSkeletalMeshBones_SocketsAndOutOfRange) {
    SkeletalMeshScene mesh;
    const StringView sockets[] = {"grip", "hat", "arm_r", "missing"};
    SceneFilters filters;
    filters.sockets = Span<const StringView>(sockets);
    filters.component = true;
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE((scene.ready && UsePose(scene)));
    scene.SetTransforms(PreviousTransform(), CurrentTransform());
    REQUIRE(scene.state.filteredSockets.Size() == 4);
    const Array<uint32> bones =
        Ints({SceneBoneCount, SceneBoneCount + 1, SceneBoneCount + 2, SceneBoneCount + 4, -1});
    const PortVmResult world = scene.Run(names::GetSkinnedBoneDataWS, bones.View(), 5);
    REQUIRE(world.ran);
    const RefValue gripNow = World(CurrentTransform(), Compose(GripLocal(), PoseCurrent(BoneArmL)));
    const RefValue gripBefore =
        World(PreviousTransform(), Compose(GripLocal(), PosePrevious(BoneArmL)));
    CHECK(BoneNear(world, 0, gripNow, Velocity(gripNow.translation, gripBefore.translation)));
    const RefValue hatNow = World(CurrentTransform(), Compose(HatLocal(), PoseCurrent(BoneRoot)));
    const RefValue hatBefore =
        World(PreviousTransform(), Compose(HatLocal(), PosePrevious(BoneRoot)));
    CHECK(BoneNear(world, 1, hatNow, Velocity(hatNow.translation, hatBefore.translation)));
    // 컴포넌트 길은 소켓만 찾는다(UE GetSocketInfoByName) — 뼈 이름 칸은 단위 변환이다.
    const RefValue identityNow = World(CurrentTransform(), RefValue{});
    const RefValue identityBefore = World(PreviousTransform(), RefValue{});
    CHECK(BoneNear(world, 2, identityNow,
                   Velocity(identityNow.translation, identityBefore.translation)));
    // 범위 밖: 크기 0(UE는 메시 없음 길에서 크기 칸을 쓰지 않는다 — PUD368 (g)).
    const Vec3d origin = RefPoint(CurrentTransform(), Vec3d::Zero());
    const Vec3d originVelocity = Velocity(origin, RefPoint(PreviousTransform(), Vec3d::Zero()));
    for (int32 row = 3; row < 5; ++row) {
        CHECK(BoneNear(world, row, RefValue{origin, Quatd::Identity(), Vec3d::Zero()},
                       originVelocity));
    }
}

// 컴포넌트 없는 길의 소켓: 뼈 이름이면 그 뼈 기준 component 값, 소켓이면 기준 pose component
// 값(크기 유지 — UE는 크기를 버림, PUD368 (aa)), 찾지 못한 이름은 단위 변환.
TEST(EnginePlumeSkeletalMeshBones_ReferenceSockets) {
    SkeletalMeshScene mesh;
    const StringView sockets[] = {"grip", "arm_r", "missing"};
    SceneFilters filters;
    filters.sockets = Span<const StringView>(sockets);
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE(scene.ready);
    const Array<uint32> bones = Ints({SceneBoneCount, SceneBoneCount + 1, SceneBoneCount + 2});
    const PortVmResult local = scene.Run(names::GetSkinnedBoneData, bones.View(), 3);
    REQUIRE(local.ran);
    const RefValue grip = Compose(GripLocal(), ReferenceComponent(BoneArmL));
    CHECK(BoneNear(local, 0, grip, Vec3d::Zero()));
    CHECK(VecNear(local, 0, ScaleSlot, Vec3d(2.0, 2.0, 1.0)));
    CHECK(!VecNear(local, 0, ScaleSlot, Vec3d(1.0, 1.0, 1.0)));
    CHECK(BoneNear(local, 1, ReferenceComponent(BoneArmR), Vec3d::Zero()));
    CHECK(BoneNear(local, 2, RefValue{}, Vec3d::Zero()));
}

// 소켓 함수: 수, At(clamp — B + s), Transform(로컬·Apply World Transform — 크기 성분 곱).
TEST(EnginePlumeSkeletalMeshBones_SocketFunctions) {
    SkeletalMeshScene mesh;
    const StringView sockets[] = {"grip", "hat"};
    SceneFilters filters;
    filters.sockets = Span<const StringView>(sockets);
    filters.component = true;
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE((scene.ready && UsePose(scene)));
    scene.SetTransforms(PreviousTransform(), CurrentTransform());
    const PortVmResult count = scene.Run(names::GetFilteredSocketCount, {});
    REQUIRE(count.ran);
    CHECK(count.Int(0, 0) == 2);

    const Array<uint32> indices = Ints({-3, 0, 1, 9});
    const PortVmResult at = scene.Run(names::GetFilteredSocket, indices.View(), 4);
    REQUIRE(at.ran);
    const int32 expectedAt[] = {6, 6, 7, 7};
    for (int32 row = 0; row < 4; ++row) {
        CHECK(at.Int(row, 0) == expectedAt[row]);
    }

    const uint32 transformInputs[] = {I(0), I(0), I(0), I(PortVmTrue), I(9), I(PortVmTrue)};
    const PortVmResult transform =
        scene.Run(names::GetFilteredSocketTransform, Span<const uint32>(transformInputs), 3);
    REQUIRE(transform.ran);
    const RefValue grip = Compose(GripLocal(), PoseCurrent(BoneArmL));
    CHECK(VecNear(transform, 0, 0, grip.translation));
    CHECK(QuatNear(transform, 0, 3, grip.rotation));
    CHECK(VecNear(transform, 0, 7, grip.scale));
    const RefValue gripWorld = World(CurrentTransform(), grip);
    CHECK(VecNear(transform, 1, 0, gripWorld.translation));
    CHECK(QuatNear(transform, 1, 3, gripWorld.rotation));
    CHECK(VecNear(transform, 1, 7, gripWorld.scale));
    const RefValue hatWorld = World(CurrentTransform(), Compose(HatLocal(), PoseCurrent(BoneRoot)));
    CHECK(VecNear(transform, 2, 0, hatWorld.translation));
}

// 필터 뼈·제외 뼈(9.21.5절 초기화 6·7): 목록 [leg, arm_l | root, arm_r, VB] — 제외 spine.
TEST(EnginePlumeSkeletalMeshBones_Filters) {
    SkeletalMeshScene mesh;
    const StringView filtered[] = {"leg", "arm_l", "nope"};
    SceneFilters filters;
    filters.bones = Span<const StringView>(filtered);
    filters.excludeBone = "spine";
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE(scene.ready);
    CHECK(scene.state.excludedBone == BoneSpine);
    const PortVmResult filteredCount = scene.Run(names::GetFilteredBoneCount, {});
    const PortVmResult unfilteredCount = scene.Run(names::GetUnfilteredBoneCount, {});
    REQUIRE((filteredCount.ran && unfilteredCount.ran));
    CHECK(filteredCount.Int(0, 0) == 2);
    CHECK(unfilteredCount.Int(0, 0) == 3);

    const Array<uint32> indices = Ints({-1, 0, 1, 2, 9});
    const PortVmResult at = scene.Run(names::GetFilteredBone, indices.View(), 5);
    const PortVmResult rest = scene.Run(names::GetUnfilteredBone, indices.View(), 5);
    REQUIRE((at.ran && rest.ran));
    const int32 expectedAt[] = {BoneLeg, BoneLeg, BoneArmL, BoneArmL, BoneArmL};
    const int32 expectedRest[] = {BoneRoot, BoneRoot, BoneArmR, BoneVirtual, BoneVirtual};
    for (int32 row = 0; row < 5; ++row) {
        CHECK(at.Int(row, 0) == expectedAt[row]);
        CHECK(rest.Int(row, 0) == expectedRest[row]);
    }

    // 필터 목록 없음 + 제외 뼈: 수 B − 1, At은 제외 뼈를 건너뛴다(UE는 제외 뼈를 포함 — PUD368
    // (f)).
    SceneFilters excludeOnly;
    excludeOnly.excludeBone = "spine";
    SkeletalMeshSceneState plain(mesh, excludeOnly);
    REQUIRE(plain.ready);
    const PortVmResult plainCount = plain.Run(names::GetUnfilteredBoneCount, {});
    const PortVmResult plainFiltered = plain.Run(names::GetFilteredBone, indices.View(), 5);
    const Array<uint32> plainIndices = Ints({0, 1, 2, 4, 9});
    const PortVmResult plainRest = plain.Run(names::GetUnfilteredBone, plainIndices.View(), 5);
    REQUIRE((plainCount.ran && plainFiltered.ran && plainRest.ran));
    CHECK(plainCount.Int(0, 0) == SceneBoneCount - 1);
    const int32 expectedPlain[] = {BoneRoot, BoneArmL, BoneArmR, BoneVirtual, BoneVirtual};
    for (int32 row = 0; row < 5; ++row) {
        CHECK(plainFiltered.Int(row, 0) == -1);
        CHECK(plainRest.Int(row, 0) == expectedPlain[row]);
    }
}

// SocketOrBone: 필터 뼈 [leg, arm_l] + 소켓 [grip, hat], 위쪽은 자르지 않는다(UE 그대로).
TEST(EnginePlumeSkeletalMeshBones_SocketOrBone) {
    SkeletalMeshScene mesh;
    const StringView filtered[] = {"leg", "arm_l"};
    const StringView sockets[] = {"grip", "hat"};
    SceneFilters filters;
    filters.bones = Span<const StringView>(filtered);
    filters.sockets = Span<const StringView>(sockets);
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE(scene.ready);
    const PortVmResult count = scene.Run(names::GetFilteredSocketOrBoneCount, {});
    REQUIRE(count.ran);
    CHECK(count.Int(0, 0) == 4);
    const Array<uint32> indices = Ints({-1, 0, 1, 2, 3, 7});
    const PortVmResult at = scene.Run(names::GetFilteredSocketOrBone, indices.View(), 6);
    REQUIRE(at.ran);
    const int32 expected[] = {
        -1, BoneLeg, BoneArmL, SceneBoneCount, SceneBoneCount + 1, SceneBoneCount + 5};
    for (int32 row = 0; row < 6; ++row) {
        CHECK(at.Int(row, 0) == expected[row]);
    }
}

// 난수 차례: 제외 뼈를 건너뛴 균등(r ≥ e면 r + 1 — UE r == e만 +1과 다름, PUD368 (d)), 필터·나머지
// 목록, 소켓, SocketOrBone.
TEST(EnginePlumeSkeletalMeshBones_Random) {
    SkeletalMeshScene mesh;
    const StringView filtered[] = {"leg", "arm_l"};
    const StringView sockets[] = {"grip", "hat"};
    SceneFilters filters;
    filters.bones = Span<const StringView>(filtered);
    filters.sockets = Span<const StringView>(sockets);
    filters.excludeBone = "spine";
    SkeletalMeshSceneState scene(mesh, filters);
    SceneFilters excludeOnly;
    excludeOnly.excludeBone = "spine";
    SkeletalMeshSceneState plain(mesh, excludeOnly);
    REQUIRE((scene.ready && plain.ready));
    const auto skip = [](int32 r) noexcept { return r >= BoneSpine ? r + 1 : r; };
    for (const int32 seed3 : Seed3s) {
        const Array<uint32> inputs = InfoInputs(Rows, seed3);
        CHECK(IntRowsMatch(scene.Run(names::RandomBone, inputs.View(), Rows), Rows, seed3,
                           [&](int32, RefRandom& random) noexcept {
                               return skip(random.RandRange(0, SceneBoneCount - 2));
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomFilteredBone, inputs.View(), Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               const int32 list[] = {BoneLeg, BoneArmL};
                               return list[random.RandRange(0, 1)];
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomUnfilteredBone, inputs.View(), Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               const int32 list[] = {BoneRoot, BoneArmR, BoneVirtual};
                               return list[random.RandRange(0, 2)];
                           }));
        CHECK(IntRowsMatch(plain.Run(names::RandomUnfilteredBone, inputs.View(), Rows), Rows, seed3,
                           [&](int32, RefRandom& random) noexcept {
                               return skip(random.RandRange(0, SceneBoneCount - 2));
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomFilteredSocket, inputs.View(), Rows), Rows, seed3,
                           [](int32, RefRandom& random) noexcept {
                               return SceneBoneCount + random.RandRange(0, 1);
                           }));
        CHECK(IntRowsMatch(scene.Run(names::RandomFilteredSocketOrBone, inputs.View(), Rows), Rows,
                           seed3, [](int32, RefRandom& random) noexcept {
                               const int32 list[] = {BoneLeg, BoneArmL, SceneBoneCount,
                                                     SceneBoneCount + 1};
                               return list[random.RandRange(0, 3)];
                           }));
        // 뽑을 소켓이 없으면 −1(난수를 쓰지 않는다).
        CHECK(IntRowsMatch(plain.Run(names::RandomFilteredSocket, inputs.View(), Rows), Rows, seed3,
                           [](int32, RefRandom&) noexcept { return -1; }));
        CHECK(IntRowsMatch(plain.Run(names::RandomFilteredBone, inputs.View(), Rows), Rows, seed3,
                           [](int32, RefRandom&) noexcept { return -1; }));
    }
}

// 분포(비결정 난수 10000행, χ² p = 0.001): 제외 뼈를 뺀 다섯 뼈가 균등, 제외 뼈는 나오지 않는다.
TEST(EnginePlumeSkeletalMeshBones_RandomDistribution) {
    SkeletalMeshScene mesh;
    SceneFilters excludeOnly;
    excludeOnly.excludeBone = "spine";
    SkeletalMeshSceneState scene(mesh, excludeOnly);
    REQUIRE(scene.ready);
    const Array<uint32> inputs = InfoInputs(DistributionRows, NondeterministicSeed3);
    const PortVmResult result = scene.Run(names::RandomBone, inputs.View(), DistributionRows);
    REQUIRE(result.ran);
    uint32 counts[SceneBoneCount] = {};
    for (int32 row = 0; row < DistributionRows; ++row) {
        const int32 bone = result.Int(row, 0);
        REQUIRE((bone >= 0 && bone < SceneBoneCount));
        ++counts[bone];
    }

    CHECK(counts[BoneSpine] == 0);
    const uint32 sampled[] = {counts[BoneRoot], counts[BoneArmL], counts[BoneArmR], counts[BoneLeg],
                              counts[BoneVirtual]};
    const double weights[] = {1.0, 1.0, 1.0, 1.0, 1.0};
    CHECK(ChiSquare(sampled, weights, 5, DistributionRows) < ChiSquare4);
}

// 메시가 없으면 모두 0·−1이다(UE 0 + i 등과 다름 — PUD368 (ab)), 뼈 데이터는 handler(0)·크기 0.
TEST(EnginePlumeSkeletalMeshBones_NoMesh) {
    SkeletalMeshScene mesh;
    const StringView filtered[] = {"leg"};
    const StringView sockets[] = {"grip"};
    SceneFilters filters;
    filters.bones = Span<const StringView>(filtered);
    filters.sockets = Span<const StringView>(sockets);
    SkeletalMeshSceneState scene(mesh, filters);
    REQUIRE(scene.ready);
    scene.SetTransforms(PreviousTransform(), CurrentTransform());
    scene.state.meshValid = false;
    const StringView counts[] = {names::GetBoneCount, names::GetFilteredBoneCount,
                                 names::GetUnfilteredBoneCount, names::GetFilteredSocketCount,
                                 names::GetFilteredSocketOrBoneCount};
    for (const StringView function : counts) {
        const PortVmResult result = scene.Run(function, {});
        REQUIRE(result.ran);
        CHECK(result.Int(0, 0) == 0);
    }

    const Array<uint32> zero = Ints({0});
    const StringView indexed[] = {names::GetParentBone, names::GetFilteredBone,
                                  names::GetUnfilteredBone, names::GetFilteredSocket,
                                  names::GetFilteredSocketOrBone};
    for (const StringView function : indexed) {
        const PortVmResult result = scene.Run(function, zero.View());
        REQUIRE(result.ran);
        CHECK(result.Int(0, 0) == -1);
    }

    const PortVmResult valid = scene.Run(names::IsValidBone, zero.View());
    REQUIRE(valid.ran);
    CHECK(valid.Int(0, 0) == 0);
    const Array<uint32> info = InfoInputs(1, DeterministicSeed3);
    const StringView randoms[] = {names::RandomBone, names::RandomFilteredBone,
                                  names::RandomUnfilteredBone, names::RandomFilteredSocket,
                                  names::RandomFilteredSocketOrBone};
    for (const StringView function : randoms) {
        const PortVmResult result = scene.Run(function, info.View());
        REQUIRE(result.ran);
        CHECK(result.Int(0, 0) == -1);
    }

    const PortVmResult world = scene.Run(names::GetSkinnedBoneDataWS, zero.View());
    REQUIRE(world.ran);
    const Vec3d origin = RefPoint(CurrentTransform(), Vec3d::Zero());
    CHECK(BoneNear(world, 0, RefValue{origin, Quatd::Identity(), Vec3d::Zero()},
                   Velocity(origin, RefPoint(PreviousTransform(), Vec3d::Zero()))));
    const uint32 socketInputs[] = {I(0), I(PortVmTrue)};
    const PortVmResult socket =
        scene.Run(names::GetFilteredSocketTransform, Span<const uint32>(socketInputs));
    REQUIRE(socket.ran);
    CHECK(VecNear(socket, 0, 0, Vec3d::Zero()));
    CHECK(QuatNear(socket, 0, 3, Quatd::Identity()));
    CHECK(VecNear(socket, 0, 7, Vec3d::Zero()));
    const PortVmResult bounds = scene.Run(names::GetPreSkinnedLocalBounds, {});
    REQUIRE(bounds.ran);
    for (uint32 slot = 0; slot < names::LocalBoundsSlots; ++slot) {
        CHECK(bounds.Float(0, slot) == 0.0f);
    }
}

// bounds: Center, Min·Max = Center ∓ Half, Extents, Half(UE 3977).
TEST(EnginePlumeSkeletalMeshBones_Bounds) {
    SkeletalMeshScene mesh;
    SkeletalMeshSceneState scene(mesh);
    REQUIRE(scene.ready);
    const PortVmResult bounds = scene.Run(names::GetPreSkinnedLocalBounds, {});
    REQUIRE(bounds.ran);
    CHECK(VecNear(bounds, 0, 0, Vec3d(1.0, 2.0, 3.0)));
    CHECK(VecNear(bounds, 0, 3, Vec3d(-4.0, -8.0, -17.0)));
    CHECK(VecNear(bounds, 0, 6, Vec3d(6.0, 12.0, 23.0)));
    CHECK(VecNear(bounds, 0, 9, Vec3d(10.0, 20.0, 40.0)));
    CHECK(VecNear(bounds, 0, 12, Vec3d(5.0, 10.0, 20.0)));
}

} // namespace engine_plume_skeletal_mesh_bone_tests_file
