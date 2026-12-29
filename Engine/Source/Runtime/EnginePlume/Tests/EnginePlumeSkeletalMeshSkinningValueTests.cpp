#include <AnimationRuntime/SkinningMatrix.h>
#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumePortTickGroups.h>
#include <TestSupport/Test.h>
#include <World/TickScheduler.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

#include "../Private/SkeletalMeshPortNames.h"
#include "EnginePlumePortVmRun.h"
#include "EnginePlumeSkeletalMeshWorld.h"

#include <math.h>

// PU8g4c 공유 skinning 값 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "공유 skinning", 9.21.5절). Body 메시 LOD 0
// (정점 0–3은 arm_l, 4–7은 leg — inverse bind 항등이라 스키닝 값 = component 공간 뼈 값 × 정점)을
// 쓰는 컴포넌트의 뼈 값을 바꾸고 World를 돌려 PreSkin·SkinOnTheFly 표면 값, 둘째 LOD 등록 채움,
// 수명, leader pose follower, 숨긴 뼈, tick 차례를 본다.
namespace engine_plume_skeletal_mesh_skinning_value_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_port_vm_test;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using Mode = PlumeSkeletalMeshSourceMode;
using Skinning = PlumeSkeletalMeshSkinningMode;
namespace names = rocks::skeletal_mesh_port;

// 값 비교 허용치(cm)다. 같은 식을 두 길(PreSkin 배열·VM 함수)로 세므로 반올림만 다르다.
constexpr float ValueTolerance = 1e-4f;
// LOD 0 boneMap에서 leg의 번호다(boneMap = 뼈 차례 그대로).
constexpr usize LegMatrix = static_cast<usize>(BoneLeg);
// leg 기준 pose(component 공간 z)와 옮긴 값이다.
constexpr float LegRestZ = -10.0f;
constexpr float LegPosedZ = -30.0f;
// lateTick 시험에서 OnLateTick이 leg를 옮기는 z다.
constexpr float LegLateZ = -50.0f;
// Skinned 출력 칸(위치·속도·Normal·Binormal·Tangent 차례 — 9.21.6절)이다.
constexpr uint32 PositionSlot = 0;
constexpr uint32 NormalSlot = 6;
constexpr uint32 BinormalSlot = 9;
constexpr uint32 TangentSlot = 12;
constexpr int32 Lod0Rows = static_cast<int32>(BodyLod0Vertices);

bool Near(float value, float expected) noexcept {
    return fabsf(value - expected) <= ValueTolerance;
}

bool NearVec(const Vec3& value, const Vec3& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

bool SameMatrix(const SkinningMatrix& left, const SkinningMatrix& right) noexcept {
    return memcmp(left.columns, right.columns, sizeof(left.columns)) == 0;
}

// leg 행렬의 이동 z(열 2의 네째 성분 — SkinningMatrix 배치)다.
float MatrixZ(const SkinningMatrix& matrix) noexcept {
    return matrix.columns[2][3];
}

// Body 메시 Poseable 컴포넌트 하나와 효과 하나다.
struct ValueScene {
    ValueScene() noexcept {
        ready = rig.ready;
        if (!ready) {
            return;
        }

        actor = rig.SpawnActor();
        body = rig.AddPoseable(actor, MeshBody);
        ready = !body.IsNull() && rig.SettleAndTick() && rig.Loaded(body);
        instance = ready ? rig.AddEffect(ObjectHandle{}) : nullptr;
        ready = ready && instance != nullptr;
    }

    SkeletalMeshPortSettings Settings(ObjectHandle component, Skinning skinning,
                                      int32 lod = 0) noexcept {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source, 0, skinning);
        settings.sourceComponent = component;
        settings.wholeMeshLod = lod;
        return settings;
    }

    // leg를 component 공간 (0, 0, z)에 두고 World를 한 번 돌린다.
    bool PoseLeg(ObjectHandle component, float z) noexcept {
        return rig.PoseBone(component, "leg", Vec3d(0.0, 0.0, static_cast<double>(z))) &&
               rig.Tick();
    }

    SkeletalMeshWorldRig rig;
    ObjectHandle actor;
    ObjectHandle body;
    PlumeSystemInstance* instance = nullptr;
    bool ready = false;
};

// LOD 0 정점 전부(행 = 정점 번호)의 GetSkinnedVertexData 결과다.
PortVmResult SkinnedVertices(SkinnedPortInstance& port) noexcept {
    uint32 inputs[Lod0Rows] = {};
    for (int32 row = 0; row < Lod0Rows; ++row) {
        inputs[row] = static_cast<uint32>(row);
    }

    return RunPortVm(names::Type, names::FunctionVersion, port.runtime, port.storage,
                     names::GetSkinnedVertexData, Span<const uint32>(inputs), Lod0Rows);
}

// 정점 vertex의 Body LOD 0 bind 위치다(사각형 0: x 0–10, 사각형 1: x 40–60, 차례 왼쪽 아래부터
// 반시계).
Vec3 BindCorner(int32 vertex) noexcept {
    const int32 quad = vertex / static_cast<int32>(SkinnedQuadCorners);
    const int32 corner = vertex % static_cast<int32>(SkinnedQuadCorners);
    const float left = quad == 0 ? 0.0f : 40.0f;
    const float size = BodyQuadSizes[quad];
    const float x = corner == 1 || corner == 2 ? left + size : left;
    const float y = corner >= 2 ? size : 0.0f;
    return Vec3(x, y, 0.0f);
}

// PreSkin 표면 값 = SkinOnTheFly 표면 값이고, PoseableMeshComponent가 쓴 뼈 값으로 스키닝한다
// (기준 pose가 아님 — leg 정점이 옮긴 만큼 움직이고 arm 정점은 그대로).
TEST(EnginePlumeSkeletalMeshSkinningValue_PreSkinMatchesSkinOnTheFly) {
    ValueScene scene;
    REQUIRE(scene.ready);
    SkinnedPortInstance fly(scene.rig.allocator, scene.Settings(scene.body, Skinning::SkinOnTheFly),
                            scene.instance);
    SkinnedPortInstance pre(scene.rig.allocator, scene.Settings(scene.body, Skinning::PreSkin),
                            scene.instance);
    REQUIRE((fly.MeshValid() && pre.MeshValid()));
    REQUIRE(fly.State().registeredLod == 0);
    REQUIRE(pre.State().registeredPreSkin);
    const PortVmResult rest = SkinnedVertices(fly);
    REQUIRE(rest.ran);
    const Vec3 legRest = rest.Vec(4, PositionSlot);
    CHECK(NearVec(legRest, BindCorner(4) + Vec3(0.0f, 0.0f, LegRestZ)));

    REQUIRE(scene.PoseLeg(scene.body, LegPosedZ));
    const PortVmResult flyValues = SkinnedVertices(fly);
    const PortVmResult preValues = SkinnedVertices(pre);
    REQUIRE((flyValues.ran && preValues.ran));
    for (int32 row = 0; row < Lod0Rows; ++row) {
        for (const uint32 slot : {PositionSlot, NormalSlot, BinormalSlot, TangentSlot}) {
            CHECK(NearVec(preValues.Vec(row, slot), flyValues.Vec(row, slot)));
        }
    }

    for (int32 row = 4; row < Lod0Rows; ++row) {
        CHECK(NearVec(flyValues.Vec(row, PositionSlot),
                      BindCorner(row) + Vec3(0.0f, 0.0f, LegPosedZ)));
    }

    for (int32 row = 0; row < 4; ++row) {
        CHECK(NearVec(flyValues.Vec(row, PositionSlot), rest.Vec(row, PositionSlot)));
    }
}

// 뼈가 움직인 뒤 다른 LOD의 첫 사용자를 등록하면 그 LOD 행렬을 지금 뼈 값으로 바로 채우고 이전 =
// 지금(속도 0)이다. 이미 쓰던 LOD는 이전 값을 지킨다. 같은 프레임 VM이 새 값을 낸다.
TEST(EnginePlumeSkeletalMeshSkinningValue_LateLodRegister) {
    ValueScene scene;
    REQUIRE(scene.ready);
    SkinnedPortInstance distantLod(
        scene.rig.allocator, scene.Settings(scene.body, Skinning::SkinOnTheFly, 1), scene.instance);
    REQUIRE(distantLod.State().skinning);
    const PlumeSkinningData& data = *distantLod.State().skinning;
    REQUIRE(scene.PoseLeg(scene.body, LegPosedZ));
    const PlumeSkinningLod& used = data.lods[1];
    REQUIRE(used.matrices[data.Current()].Size() > LegMatrix);
    CHECK(Near(MatrixZ(used.matrices[data.Current()][LegMatrix]), LegPosedZ));
    CHECK(Near(MatrixZ(used.matrices[data.Previous()][LegMatrix]), LegRestZ));

    SkinnedPortInstance closeLod(
        scene.rig.allocator, scene.Settings(scene.body, Skinning::SkinOnTheFly, 0), scene.instance);
    REQUIRE(closeLod.State().skinning.Get() == &data);
    const PlumeSkinningLod& added = data.lods[0];
    REQUIRE(added.matrices[data.Current()].Size() == added.matrices[data.Previous()].Size());
    REQUIRE(added.matrices[data.Current()].Size() > LegMatrix);
    for (usize bone = 0; bone < added.matrices[data.Current()].Size(); ++bone) {
        CHECK(SameMatrix(added.matrices[data.Current()][bone],
                         added.matrices[data.Previous()][bone]));
    }

    CHECK(Near(MatrixZ(added.matrices[data.Current()][LegMatrix]), LegPosedZ));
    CHECK(Near(MatrixZ(used.matrices[data.Previous()][LegMatrix]), LegRestZ));
    const PortVmResult values = SkinnedVertices(closeLod);
    REQUIRE(values.ran);
    CHECK(NearVec(values.Vec(4, PositionSlot), BindCorner(4) + Vec3(0.0f, 0.0f, LegPosedZ)));
}

// PreSkin 인스턴스 둘 가운데 먼저 등록한 쪽을 지워도 정점 창은 항목 lease로 살고, 남은 쪽의 tick이
// 새 뼈 값으로 다시 스키닝한다(지금 = 새 값, 이전 = 옛 값).
TEST(EnginePlumeSkeletalMeshSkinningValue_PreSkinLifetime) {
    ValueScene scene;
    REQUIRE(scene.ready);
    SkinnedPortInstance first(scene.rig.allocator, scene.Settings(scene.body, Skinning::PreSkin),
                              scene.instance);
    SkinnedPortInstance second(scene.rig.allocator, scene.Settings(scene.body, Skinning::PreSkin),
                               scene.instance);
    REQUIRE((first.State().skinning && second.State().skinning));
    const PlumeSkinningData& data = *second.State().skinning;
    const PlumeSkinningLod& lod = data.lods[0];
    REQUIRE(lod.preSkinUsers == 2);
    first.Destroy();
    CHECK(lod.preSkinUsers == 1);
    REQUIRE(lod.vertices.HasValue());
    CHECK(lod.lease.IsValid());

    REQUIRE(scene.PoseLeg(scene.body, LegPosedZ));
    REQUIRE(lod.vertices.HasValue());
    const Array<Vec3>& now = lod.preSkinned.positions[data.Current()];
    const Array<Vec3>& before = lod.preSkinned.positions[data.Previous()];
    REQUIRE(now.Size() == BodyLod0Vertices);
    REQUIRE(before.Size() == BodyLod0Vertices);
    for (int32 vertex = 4; vertex < Lod0Rows; ++vertex) {
        const usize at = static_cast<usize>(vertex);
        CHECK(NearVec(now[at], BindCorner(vertex) + Vec3(0.0f, 0.0f, LegPosedZ)));
        CHECK(NearVec(before[at], BindCorner(vertex) + Vec3(0.0f, 0.0f, LegRestZ)));
    }

    const PortVmResult values = SkinnedVertices(second);
    REQUIRE(values.ran);
    CHECK(NearVec(values.Vec(5, PositionSlot), BindCorner(5) + Vec3(0.0f, 0.0f, LegPosedZ)));
}

// leader pose를 따르는 follower: 항목 뼈 값 = follower 컴포넌트 component 공간(leader가 쓴 값).
TEST(EnginePlumeSkeletalMeshSkinningValue_LeaderPoseFollower) {
    ValueScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle follower = scene.rig.AddPoseable(scene.actor, MeshBody);
    REQUIRE(!follower.IsNull());
    REQUIRE(scene.rig.SettleAndTick());
    REQUIRE(scene.rig.Loaded(follower));
    auto attached = scene.rig.world->With<SkinnedMeshComponent>(
        follower, [&](SkinnedMeshComponent& mesh) noexcept {
            return mesh.SetLeaderPoseComponent(scene.body).IsOk();
        });
    REQUIRE((attached && attached.Value()));

    SkinnedPortInstance port(scene.rig.allocator, scene.Settings(follower, Skinning::SkinOnTheFly),
                             scene.instance);
    REQUIRE(port.State().skinning);
    const PlumeSkinningData& data = *port.State().skinning;
    CHECK(data.component == follower);
    REQUIRE(scene.PoseLeg(scene.body, LegPosedZ));
    const Transform3f followed = scene.rig.ComponentBone(follower, BoneLeg);
    CHECK(Near(followed.translation.z, LegPosedZ));
    const Transform3f& entry = data.componentSpace[data.Current()][LegMatrix];
    CHECK(entry.translation.x == followed.translation.x);
    CHECK(entry.translation.y == followed.translation.y);
    CHECK(entry.translation.z == followed.translation.z);
    const PortVmResult values = SkinnedVertices(port);
    REQUIRE(values.ran);
    CHECK(NearVec(values.Vec(4, PositionSlot), BindCorner(4) + Vec3(0.0f, 0.0f, LegPosedZ)));
}

// 숨긴 뼈: 항목 뼈 값·행렬·표면 값이 숨기지 않은 값이다(크기 0으로 접지 않음 — UE와 같다,
// PUD379).
TEST(EnginePlumeSkeletalMeshSkinningValue_HiddenBone) {
    ValueScene scene;
    REQUIRE(scene.ready);
    SkinnedPortInstance port(scene.rig.allocator,
                             scene.Settings(scene.body, Skinning::SkinOnTheFly), scene.instance);
    REQUIRE(port.State().skinning);
    auto hidden = scene.rig.world->With<SkinnedMeshComponent>(
        scene.body, [](SkinnedMeshComponent& mesh) noexcept {
            return mesh.HideBone(static_cast<uint32>(BoneLeg)).IsOk();
        });
    REQUIRE((hidden && hidden.Value()));
    REQUIRE(scene.rig.Tick());

    const PlumeSkinningData& data = *port.State().skinning;
    CHECK(data.tickedFrame == scene.rig.plume->FrameIndex());
    const Transform3f& leg = data.componentSpace[data.Current()][LegMatrix];
    CHECK(Near(leg.translation.z, LegRestZ));
    CHECK(leg.scale.x == 1.0f);
    CHECK(leg.scale.y == 1.0f);
    CHECK(leg.scale.z == 1.0f);
    const SkinningMatrix& matrix = data.lods[0].matrices[data.Current()][LegMatrix];
    CHECK(matrix.columns[0][0] == 1.0f);
    CHECK(matrix.columns[1][1] == 1.0f);
    CHECK(matrix.columns[2][2] == 1.0f);
    CHECK(Near(MatrixZ(matrix), LegRestZ));
    const PortVmResult values = SkinnedVertices(port);
    REQUIRE(values.ran);
    for (int32 row = 4; row < Lod0Rows; ++row) {
        CHECK(NearVec(values.Vec(row, PositionSlot), BindCorner(row) + Vec3(0.0f, 0.0f, LegRestZ)));
    }
}

// tick 차례: 항목 phase와 requireCurrentFrameData 인스턴스의 TickGroups first는 컴포넌트 tick
// phase 다음 Plume phase다(PrePhysics → 1, PostPhysics → 2, PreRender → 3). physics 섞기를 켜면
// 선행이 Physics와 max — 지금 phase 대응에서 값이 같다. requireCurrentFrameData가 거짓이면 제한
// 없음(first 0)이다. 볼 때마다 다시 센다(실행 중 바꾼 phase를 따른다).
TEST(EnginePlumeSkeletalMeshSkinningValue_TickPhase) {
    ValueScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle skeletal = scene.rig.AddSkeletal(scene.actor, MeshBody);
    REQUIRE(!skeletal.IsNull());
    REQUIRE(scene.rig.SettleAndTick());
    REQUIRE(scene.rig.Loaded(skeletal));
    World& world = *scene.rig.world;

    SkinnedPortInstance current(scene.rig.allocator,
                                scene.Settings(skeletal, Skinning::SkinOnTheFly), scene.instance);
    SkeletalMeshPortSettings lagging = scene.Settings(skeletal, Skinning::SkinOnTheFly);
    lagging.requireCurrentFrameData = false;
    SkinnedPortInstance last(scene.rig.allocator, Move(lagging), scene.instance);
    REQUIRE((current.MeshValid() && last.MeshValid()));

    const struct {
        TickPhase phase;
        uint32 expected;
    } cases[] = {{TickPhase::PrePhysics, PlumePostPhysicsPhase},
                 {TickPhase::PostPhysics, PlumeLateUpdatePhase},
                 {TickPhase::PreRender, PlumePreRenderPhase}};
    for (const auto& item : cases) {
        REQUIRE(world.SetTickPhase(skeletal, item.phase));
        CHECK(PlumeSkinningDataCache::EntryPhase(world, skeletal) == item.expected);
        CHECK(current.runtime.TickGroups(current.storage).first == item.expected);
        CHECK(last.runtime.TickGroups(last.storage).first == 0);
    }

    REQUIRE(world.SetTickPhase(skeletal, TickPhase::PrePhysics));
    auto blended =
        world.With<SkeletalMeshComponent>(skeletal, [](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetEnablePhysicsBlending(true);
            return mesh.IsPhysicsBlendingEnabled();
        });
    REQUIRE((blended && blended.Value()));
    CHECK(PlumeSkinningDataCache::EntryPhase(world, skeletal) ==
          PlumeNextPhaseAfter(TickPhase::Physics));
    CHECK(PlumeNextPhaseAfter(TickPhase::Physics) == PlumePostPhysicsPhase);
    CHECK(current.runtime.TickGroups(current.storage).first == PlumePostPhysicsPhase);

    // Poseable(SkeletalMeshComponent가 아님)은 섞기 판정 없이 phase만 본다.
    CHECK(PlumeSkinningDataCache::EntryPhase(world, scene.body) == PlumePostPhysicsPhase);
    // 컴포넌트가 없으면 마지막 phase다.
    CHECK(PlumeSkinningDataCache::EntryPhase(world, ObjectHandle{}) == PlumePreRenderPhase);
}

// lateTick 컴포넌트(시험 클래스 — lateTick은 생성자에서만 정한다): 항목 tick phase와
// requireCurrentFrameData 인스턴스의 TickGroups first는 선행 LateUpdate 다음 phase(PreRender)다.
// 한 프레임에 OnTick이 leg를 LegPosedZ로, OnLateTick이 LegLateZ로 옮기면 항목 지금 값은
// LateUpdate에서 쓴 LegLateZ다(phase 1·2에서 tick했다면 LegPosedZ). 이전 값은 옮기기 앞 pose다.
TEST(EnginePlumeSkeletalMeshSkinningValue_LateTickComponent) {
    ValueScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle late = scene.rig.AddSkinned<LateTickPoseableMesh>(scene.actor, MeshBody);
    REQUIRE(!late.IsNull());
    REQUIRE(scene.rig.SettleAndTick());
    REQUIRE(scene.rig.Loaded(late));
    World& world = *scene.rig.world;
    CHECK(PlumeSkinningDataCache::EntryPhase(world, late) == PlumePreRenderPhase);
    CHECK(PlumeNextPhaseAfter(TickPhase::LateUpdate) == PlumePreRenderPhase);

    SkinnedPortInstance port(scene.rig.allocator, scene.Settings(late, Skinning::SkinOnTheFly),
                             scene.instance);
    REQUIRE(port.MeshValid());
    CHECK(port.runtime.TickGroups(port.storage).first == PlumePreRenderPhase);
    REQUIRE(port.State().skinning);
    const PlumeSkinningData& data = *port.State().skinning;
    const Name leg = scene.rig.Intern("leg");
    auto armed = world.With<LateTickPoseableMesh>(late, [&](LateTickPoseableMesh& mesh) noexcept {
        mesh.MoveInLateTick(leg, Vec3d(0.0, 0.0, static_cast<double>(LegLateZ)));
    });
    REQUIRE(armed);
    REQUIRE(scene.PoseLeg(late, LegPosedZ));
    auto moved = world.With<LateTickPoseableMesh>(
        late, [](LateTickPoseableMesh& mesh) noexcept { return mesh.lateMoved; });
    REQUIRE((moved && moved.Value()));
    CHECK(data.tickedFrame == scene.rig.plume->FrameIndex());
    CHECK(Near(data.componentSpace[data.Current()][LegMatrix].translation.z, LegLateZ));
    CHECK(Near(data.componentSpace[data.Previous()][LegMatrix].translation.z, LegRestZ));
}

} // namespace engine_plume_skeletal_mesh_skinning_value_tests_file
