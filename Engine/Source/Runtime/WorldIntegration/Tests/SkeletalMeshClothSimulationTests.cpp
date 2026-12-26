#include "RagdollTestSupport.h"

#include "../Private/Components/SkeletalMeshClothHitch.h"

#include <Base/Compiler.h>
#include <Cloth/ClothCollisionSourceBodies.h>
#include <Cloth/ClothEnvironmentSettings.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Platform/Fatal.h>
#include <Task/WorkerScheduler.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>
#include <WorldIntegration/Physics/ClothEnvironmentGeometry.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/WorldCollision.h>
#include <World/Physics/QueryFilter.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>

// SkeletalMeshComponent 천 인스턴스 시험이다(Docs/Design/ClothSimulation 13.3.5–13.3.13절 —
// CX7b1b2a): 만들기 조건(물리 장면·허용·CVar·천 없는 메시·메시 교체), 만든 직후 빈 결과와 첫 진행
// 뒤 결과, 진행 막기(disableClothSimulation·보이지 않음), 돌지 않는 프레임(정지·CVar·천 없는 LOD),
// teleport 문턱 거리, GetCurrentClothingData 기다림 칸, hitch 식, bounds·HardReset(CX7b1b2b),
// worker 작업·합류 자리·합류 항목 등록·물리 섞기 시작·진행 중 지우기(CX7b2 — 13.3.12절), 충돌
// 원천·다시 모으기 표지·transform teleport·pose 확정 알림(CX7c1 — 13.4절), 환경 충돌(CX7c2a·b,
// ISM 인스턴스 body CX7c2b3 — 13.4.7–13.4.9절), leader pose 묶기·렌더 값·합류·되돌림(CX7d —
// 13.5절).
namespace rocks::test::skeletal_mesh_cloth_simulation_tests_file {

// 천 결과 관찰 항목이 부르는 동작과 기록이다(13.3.12절 시험).
struct ClothSimProbe {
    ObjectHandle mesh;
    // PostPhysics(천 1번 항목 뒤)·LateUpdate에서 부른다(null이면 건너뛴다).
    void (*post)(World& world, ClothSimProbe& probe) noexcept = nullptr;
    void (*late)(World& world, ClothSimProbe& probe) noexcept = nullptr;
    // 시험이 쓰는 기록·인자 칸이다.
    Vec3 position;
    bool found = false;
    int calls = 0;
    int action = 0;
    void* context = nullptr;
};

// PostPhysics OnTick(선행은 천 1번 항목)과 LateUpdate OnLateTick에서 probe를 부른다.
class ClothSimObserver final : public Component {
    ROCKS_NATIVE_TYPE(ClothSimObserver, Component, 0x3c71e5a90d2b4f86ull, 0x8a4f2c17e6d93b05ull)

public:
    explicit ClothSimObserver(Allocator& allocator) noexcept : Component(allocator) {
        TickSettings& tick = PrimaryTick();
        tick.tick = true;
        tick.phase = TickPhase::PostPhysics;
        tick.lateTick = true;
    }

    ClothSimProbe* probe = nullptr;

protected:
    void OnTick(const TickContext&) noexcept override {
        if (probe != nullptr && probe->post != nullptr) {
            probe->post(GetWorld(), *probe);
        }
    }

    void OnLateTick(const TickContext&) noexcept override {
        if (probe != nullptr && probe->late != nullptr) {
            probe->late(GetWorld(), *probe);
        }
    }
};

using ragdoll_test_support::UsePhysicsWorld;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SettingsFixture;
using skinned_mesh_component_tests_file::SkinnedAssets;
using skinned_mesh_component_tests_file::VillainAsset;

namespace {

constexpr double ClothSimFrame = 1.0 / 60.0;
// 천 항목은 첫 주 Tick이 등록하므로 첫 결과까지 두 프레임을 진행한다.
constexpr int ClothSimFirstResultFrames = 2;
// 자유 정점이 고정 정점에 매달려 메시 bounds 아래로 늘어질 만큼의 프레임 수다(0.5초).
constexpr int ClothSimHangFrames = 30;
constexpr StringView ClothSimEnabledName = "physics.cloth.enabled";
constexpr StringView ClothSimWorkerName = "physics.cloth.use_worker_thread";
constexpr StringView ClothSimWaitName = "physics.cloth.wait_for_task";
// worker 갈래 시험의 scheduler 설정이다.
constexpr uint32 ClothSimWorkers = 2;
constexpr uint32 ClothSimInFlight = 64;
// 꽉 찬 scheduler는 칸 하나를 이벤트로 쥐어 모든 Submit을 CapacityExceeded로 거부한다
// (WorkerScheduler.h). 이 scheduler만 worker가 하나다: World GC 병렬 표식이 worker 수만큼
// 제출하므로 칸을 푼 뒤 World를 내릴 때 거부되지 않게 한다.
constexpr uint32 ClothSimSaturatedWorkers = 1;
constexpr uint32 ClothSimSaturatedInFlight = 1;
// 진행 중 지우기 시험의 LateUpdate 동작과 남은 작업 시험의 멈춘 프레임 수다.
constexpr int ClothSimActionNone = 0;
constexpr int ClothSimActionRecreate = 1;
constexpr int ClothSimActionSwapMesh = 2;
constexpr int ClothSimActionWait = 3;
constexpr int ClothSimHeldFrames = 2;
// 세 갈래 비교에서 프레임마다 컴포넌트를 옮기는 거리(cm)다(관성이 결과에 들어가게).
constexpr double ClothSimStride = 2.0;
// 합류 자리 시험의 관찰 프레임 수다(첫 결과 뒤 자유 정점이 매 프레임 움직이는 구간).
constexpr int ClothSimObservedFrames = 6;
// 물리 섞기 시험: 천 weight를 두는 arm 본, arm 끝 고정 정점(1번 — arm 공간 (10, 0, 0))과 그
// 쉼 위치(루트 공간 (20, 0, 0)), 섞기로 arm이 쳐질 때까지의 프레임 수, 위치 허용 오차(cm)다.
constexpr uint16 ClothSimArmBone = 1;
constexpr uint32 ClothSimArmVertex = 1;
const Vec3 ClothSimArmLocal(10.0f, 0.0f, 0.0f);
const Vec3 ClothSimArmRest(20.0f, 0.0f, 0.0f);
constexpr int ClothSimBlendFrames = 20;
constexpr float ClothSimBlendTolerance = 1.0e-2f;
constexpr float ClothSimBlendMoved = 1.0f;
// 시험 메시 LOD 수와 천 LOD 비트다. 시험 메시 최소 LOD가 1이라 자동 예측 LOD는 1이다.
constexpr uint32 ClothSimLods = 2;
constexpr uint32 ClothSimAllLods = 3u;
// LOD 셋 가운데 LOD 1만 천이 있는 메시와 천 없는 LOD 2를 고르는 강제 값이다.
constexpr uint32 ClothSimThreeLods = 3;
constexpr uint32 ClothSimSecondLodOnly = 2u;
constexpr int32 ClothSimForceLastLod = 3;
// 시험 천 정점 수·고정 정점 0·자유 정점 3의 기준 위치(cm)다(AddTestCloth).
constexpr usize ClothSimVertices = 4;
constexpr uint32 ClothSimFreeVertex = 3;
const Vec3 ClothSimFreeRest(10.0f, 10.0f, 0.0f);
constexpr float ClothSimTolerance = 1.0e-3f;
// teleport 시험: 옮기는 거리(cm — 기본 문턱 300보다 크다)와 결과 거리 판정 값이다. teleport면
// skin pose로 reset한 뒤 한 프레임 낙하(1 cm 안쪽)만 남고, 아니면 고정 정점에 이어진 늘이기
// 구속에 끌려 7 cm 남짓 뒤처진다.
constexpr double ClothSimJump = 1000.0;
constexpr float ClothSimNear = 2.0f;
constexpr float ClothSimFar = 5.0f;

float ClothSimDistance(const Vec3& a, const Vec3& b) noexcept {
    const Vec3 d = a - b;
    return math::Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

// 물리 장면이 있는 Game World(physics가 참)나 물리 없는 Game World와 천 시험 메시 컴포넌트다.
struct ClothSimRig {
    explicit ClothSimRig(bool physics = true, WorkerScheduler* scheduler = nullptr) noexcept
        : settings(fixture), assets(fixture) {
        ready = fixture.registered && settings.ready && assets.ready;
        if (ready) {
            auto token = RegisterNativeClass<ClothSimObserver>(fixture.types);
            observerRegistered = token.IsOk();
            ready = observerRegistered;
            if (token) {
                observerToken = token.Value();
            }
        }

        if (ready && physics) {
            ready = UsePhysicsWorld(fixture, subsystems, scheduler);
        } else if (ready) {
            ready = fixture.world->Initialize().IsOk() && fixture.world->BeginPlay().IsOk();
        }
    }

    // 새 Actor에 lodCount LOD·clothLodMask 천 메시 컴포넌트를 더한다(실패면 빈 handle).
    ObjectHandle AddMesh(uint32 clothLodMask, uint32 lodCount = ClothSimLods) noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return {};
        }

        const ObjectHandle mesh = added.Value();
        return Apply(mesh, clothLodMask, lodCount) ? mesh : ObjectHandle{};
    }

    // 메시 사본을 바꿔 넣는다(메시 교체). asset은 컴포넌트 메시 에셋 id다.
    bool Apply(ObjectHandle mesh, uint32 clothLodMask, uint32 lodCount = ClothSimLods,
               AssetId asset = HeroAsset) noexcept {
        return ApplyShared(
            mesh, asset,
            assets.ReadWithLods(fixture.allocator, lodCount, 0, {}, false, clothLodMask));
    }

    // 읽어 둔 메시 사본을 asset 메시로 넣는다.
    bool ApplyShared(ObjectHandle mesh, AssetId asset,
                     const SharedPtr<const SkinnedMeshShared>& shared) noexcept {
        auto applied = fixture.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept -> Result<void> {
                SoftObjectRef<SkinnedAsset> reference(fixture.allocator);
                if (auto assigned = reference.TryAssign(asset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = component.SetSkinnedAsset(reference); !set) {
                    return set;
                }

                return component.ApplyLoadedSkinnedMesh(asset, shared);
            });
        return shared && applied.IsOk();
    }

    // 메시 없는 메시 컴포넌트를 새 Actor에 더한다(실패면 빈 handle).
    ObjectHandle AddBareMesh() noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // 관찰 Component가 있는 World를 먼저 없앤 뒤 그 타입 등록을 푼다.
    ~ClothSimRig() noexcept {
        fixture.world.Reset();
        if (observerRegistered) {
            CHECK(fixture.types.Unregister(observerToken).IsOk());
        }
    }

    ClothSimRig(const ClothSimRig&) = delete;
    ClothSimRig& operator=(const ClothSimRig&) = delete;

    template <class Fn>
    bool With(ObjectHandle mesh, Fn&& fn) noexcept {
        auto called = fixture.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept {
                fn(component);
                return true;
            });
        return called && called.Value();
    }

    // probe.mesh 천 1번 항목 뒤 PostPhysics와 LateUpdate에서 probe를 부르는 관찰 Component를
    // 더한다.
    bool AddObserver(ClothSimProbe& probe) noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return false;
        }

        auto added = fixture.world->AddComponent<ClothSimObserver>(actor.Value());
        if (!added) {
            return false;
        }

        auto set = fixture.world->With<ClothSimObserver>(added.Value(),
                                                         [&](ClothSimObserver& observer) noexcept {
                                                             observer.probe = &probe;
                                                             return true;
                                                         });
        const TickPoint observer{added.Value(), TickHook::Update};
        const TickPoint cloth{probe.mesh,
                              TickFunctionHook(SkeletalMeshComponent::ClothPhysicsTickFunction)};
        return set && set.Value() && fixture.world->AddTickPrerequisite(observer, cloth).IsOk();
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(fixture.world->Tick(ClothSimFrame));
        }
    }

    // 천 0번 결과의 vertex 위치다(결과가 없으면 거짓). 기다림 칸을 켠다.
    bool Position(ObjectHandle mesh, uint32 vertex, Vec3& out) noexcept {
        bool found = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            component.SetWaitForParallelClothTask(true);
            found = component.GetClothSimulatedPosition(0, vertex, out);
        }));
        return found;
    }

    bool HasSimulation(ObjectHandle mesh) noexcept {
        bool has = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            has = component.HasClothingSimulation();
        }));
        return has;
    }

    ClothTeleportMode Mode(ObjectHandle mesh) noexcept {
        ClothTeleportMode mode = ClothTeleportMode::None;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            mode = component.GetClothTeleportMode();
        }));
        return mode;
    }

    Fixture fixture;
    SettingsFixture settings;
    SkinnedAssets assets;
    WorldSubsystemType subsystems[1];
    TypeRegistrationToken observerToken{};
    bool observerRegistered = false;
    bool ready = false;
};

// 기다림 꺼짐을 지키며 지금 천 결과(아직 합류하지 않은 작업은 반영 전)의 vertex 위치를 읽는다.
// GetCurrentClothingData의 첫 호출은 Warning 뒤 칸을 켜므로 두 번째 호출로 읽고 칸을 다시 끈다
// (다음 등록 판정은 꺼짐 그대로다 — 시작한 작업의 합류 자리는 시작 때 정해진다).
bool ClothSimPeek(SkeletalMeshComponent& component, uint32 vertex, Vec3& out) noexcept {
    const bool waits = component.WaitsForParallelClothTask();
    (void)component.GetCurrentClothingData();
    const Span<const ClothSimResult> data = component.GetCurrentClothingData();
    component.SetWaitForParallelClothTask(waits);
    if (data.IsEmpty() || vertex >= data[0].positions.Size()) {
        return false;
    }

    out = data[0].positions[vertex];
    return true;
}

// 관찰 항목에서 probe.mesh 자유 정점을 ClothSimPeek로 읽는다.
void ClothSimPeekFree(World& world, ClothSimProbe& probe) noexcept {
    ++probe.calls;
    probe.found = false;
    CHECK(world.With<SkeletalMeshComponent>(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
        probe.found = ClothSimPeek(c, ClothSimFreeVertex, probe.position);
        return true;
    }));
}

// 컴포넌트를 프레임마다 옮기며 hang 프레임을 돌린 뒤 천 0번 정점 위치를 모은다. workerOn이
// 거짓이면 CVar physics.cloth.use_worker_thread를 끈다. occupied가 있으면 World를 내리기 전에
// 완료한다(GC 병렬 표식은 제출 실패를 오류로 다뤄 꽉 찬 scheduler로는 World Shutdown이 실패한다).
bool ClothSimRunScene(WorkerScheduler* scheduler, bool workerOn, Vec3 (&out)[ClothSimVertices],
                      const WorkerTaskEvent* occupied = nullptr) noexcept {
    ClothSimRig rig(true, scheduler);
    if (!rig.ready || (!workerOn && !rig.settings.Assign(ClothSimWorkerName, "false"))) {
        return false;
    }

    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    if (mesh.IsNull()) {
        return false;
    }

    for (int frame = 0; frame < ClothSimHangFrames; ++frame) {
        const double x = ClothSimStride * static_cast<double>(frame);
        CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetWorldLocationAndRotation(Vec3d(x, 0.0, 0.0), Quatd::Identity()));
        }));
        rig.Frames(1);
    }

    bool read = true;
    for (uint32 vertex = 0; vertex < ClothSimVertices; ++vertex) {
        read = read && rig.Position(mesh, vertex, out[vertex]);
    }

    if (occupied != nullptr) {
        CHECK(occupied->TryTrigger());
    }

    return read;
}

bool ClothSimSame(const Vec3 (&a)[ClothSimVertices], const Vec3 (&b)[ClothSimVertices]) noexcept {
    for (usize vertex = 0; vertex < ClothSimVertices; ++vertex) {
        if (a[vertex].x != b[vertex].x || a[vertex].y != b[vertex].y ||
            a[vertex].z != b[vertex].z) {
            return false;
        }
    }

    return true;
}

WorkerSchedulerConfig ClothSimSchedulerConfig(uint32 inFlight,
                                              uint32 workers = ClothSimWorkers) noexcept {
    WorkerSchedulerConfig config;
    config.workerCount = workers;
    config.maxInFlight = inFlight;
    return config;
}

} // namespace

// 만든 직후 결과는 비어 있고(문맥 LOD 없음 — 13.3.5절 8), 첫 진행 뒤 천마다 결과가 있다. 고정
// 정점은 skin 위치에 있고 자유 정점은 중력으로 내려간다. 범위 밖 번호는 거짓이다.
TEST(SkeletalMeshClothSim_CreateThenStep) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.HasClothingSimulation());
        c.SetWaitForParallelClothTask(true);
        const Span<const ClothSimResult> data = c.GetCurrentClothingData();
        REQUIRE(data.Size() == 1);
        CHECK(data[0].positions.IsEmpty());
    }));

    rig.Frames(ClothSimFirstResultFrames);
    Vec3 pinned;
    REQUIRE(rig.Position(mesh, 0, pinned));
    CHECK(ClothSimDistance(pinned, Vec3(0.0f, 0.0f, 0.0f)) <= ClothSimTolerance);
    Vec3 first;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, first));
    rig.Frames(10);
    Vec3 later;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, later));
    CHECK(later.z < first.z);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetCurrentClothingData()[0].positions.Size() == ClothSimVertices);
        Vec3 unused;
        CHECK(!c.GetClothSimulatedPosition(0, static_cast<uint32>(ClothSimVertices), unused));
        CHECK(!c.GetClothSimulatedPosition(1, 0, unused));
    }));
}

// 인스턴스를 만들지 않는 조건: 물리 장면 없음, allowClothActors 꺼짐(RecreateClothingActors가
// 반영), CVar 꺼짐, 천 없는 메시. 메시 교체는 다시 만든다.
TEST(SkeletalMeshClothSim_CreationConditions) {
    {
        ClothSimRig plainWorld(false);
        REQUIRE(plainWorld.ready);
        const ObjectHandle mesh = plainWorld.AddMesh(ClothSimAllLods);
        REQUIRE(!mesh.IsNull());
        CHECK(!plainWorld.HasSimulation(mesh));
    }

    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.HasSimulation(mesh));
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(false);
        CHECK(c.HasClothingSimulation());
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
        c.SetAllowClothActors(true);
        CHECK(c.RecreateClothingActors());
        CHECK(c.HasClothingSimulation());
    }));

    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "false"));
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
    }));
    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "true"));

    const ObjectHandle plain = rig.AddMesh(0);
    REQUIRE(!plain.IsNull());
    CHECK(!rig.HasSimulation(plain));

    // 메시 교체: 천 없는 사본이면 지우고, 천 있는 사본이면 다시 만든다.
    REQUIRE(rig.Apply(mesh, 0));
    CHECK(!rig.HasSimulation(mesh));
    REQUIRE(rig.Apply(mesh, ClothSimAllLods));
    CHECK(rig.HasSimulation(mesh));
}

// disableClothSimulation이면 진행하지 않고(결과 그대로), 보이지 않으면 다음 진행을 reset으로 건다.
// 진행한 프레임은 teleport 모드를 지운다.
TEST(SkeletalMeshClothSim_StepGates) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(2);
    Vec3 before;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, before));

    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetDisableClothSimulation(true); }));
    rig.Frames(3);
    Vec3 frozen;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, frozen));
    CHECK(ClothSimDistance(frozen, before) == 0.0f);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetDisableClothSimulation(false);
        c.SetVisibilityBasedPoseTick(
            VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered);
    }));
    rig.Frames(1);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::TeleportAndReset);
    Vec3 hidden;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hidden));
    CHECK(ClothSimDistance(hidden, before) == 0.0f);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    rig.Frames(1);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
}

// 천 항목이 돌지 않는 프레임: 정지·CVar 꺼짐이면 결과 공간만 맞추고(결과 유지, teleport 모드는
// 지우지 않음), 예측 LOD에 천이 없으면 다음 진행을 reset으로 건다.
TEST(SkeletalMeshClothSim_NotTickingFrames) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimFirstResultFrames);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SuspendClothingSimulation();
        c.ForceClothNextUpdateTeleport();
    }));
    rig.Frames(1);
    Vec3 position;
    CHECK(rig.Position(mesh, ClothSimFreeVertex, position));
    CHECK(rig.Mode(mesh) == ClothTeleportMode::Teleport);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept { c.ResumeClothingSimulation(); }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);

    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "false"));
    rig.Frames(1);
    CHECK(rig.Position(mesh, ClothSimFreeVertex, position));
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "true"));

    const ObjectHandle partial = rig.AddMesh(ClothSimSecondLodOnly, ClothSimThreeLods);
    REQUIRE(!partial.IsNull());
    CHECK(rig.HasSimulation(partial));
    CHECK(rig.With(partial, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetForcedLodModel(ClothSimForceLastLod));
    }));
    rig.Frames(1);
    CHECK(rig.Mode(partial) == ClothTeleportMode::TeleportAndReset);
}

// 루트 본이 거리 문턱(기본 300 cm)보다 멀리 옮겨지면 teleport라 자유 정점이 기준 본 근처에 남고,
// 문턱을 끄면(0) 관성으로 뒤처진다. 판정 뒤 앞 루트 본 행렬은 지금 값이다.
TEST(SkeletalMeshClothSim_TeleportDistance) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle teleported = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle dragged = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!teleported.IsNull() && !dragged.IsNull());
    CHECK(rig.With(dragged, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTeleportDistanceThreshold(0.0f));
    }));
    rig.Frames(2);

    const ObjectHandle moved[] = {teleported, dragged};
    for (const ObjectHandle mesh : moved) {
        CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetWorldLocationAndRotation(Vec3d(ClothSimJump, 0.0, 0.0), Quatd::Identity()));
        }));
    }

    rig.Frames(1);
    Vec3 near;
    Vec3 far;
    REQUIRE(rig.Position(teleported, ClothSimFreeVertex, near));
    REQUIRE(rig.Position(dragged, ClothSimFreeVertex, far));
    CHECK(ClothSimDistance(near, ClothSimFreeRest) < ClothSimNear);
    CHECK(ClothSimDistance(far, ClothSimFreeRest) > ClothSimFar);
    CHECK(rig.With(teleported, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PreviousRootBoneMatrix().m[12] == c.RootBoneWorldMatrix().m[12]);
    }));
}

// 컴포넌트 bounds가 천 결과를 포함한다(13.3.10절): 천이 메시 아래로 늘어지면 bounds 아래 끝이 그
// 정점까지 내려가고, 인스턴스를 지우면 메시 bounds로 돌아간다.
TEST(SkeletalMeshClothSim_BoundsIncludeCloth) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimHangFrames);
    Vec3 hanging;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hanging));
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        const double clothBottom = c.Bounds().origin.z - c.Bounds().boxExtent.z;
        CHECK(clothBottom <= static_cast<double>(hanging.z) + ClothSimTolerance);
        c.SetAllowClothActors(false);
        CHECK(c.RecreateClothingActors());
        const double meshBottom = c.Bounds().origin.z - c.Bounds().boxExtent.z;
        CHECK(meshBottom > static_cast<double>(hanging.z));
        CHECK(clothBottom < meshBottom);
    }));
}

// HardReset(SetClothTeleportMode — UE 공개 칸 쓰기)은 다음 진행에서 solver를 지금 문맥으로 다시
// 만든다(13.3.5절): 늘어진 천이 skin pose로 돌아가고 모드가 지워진다. 바꾼 geometry 배율도 이때
// 반영된다(오류 없이 진행).
TEST(SkeletalMeshClothSim_HardResetRebuilds) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimHangFrames);
    Vec3 hanging;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hanging));
    CHECK(ClothSimDistance(hanging, ClothSimFreeRest) > ClothSimFar);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetClothTeleportMode(ClothTeleportMode::HardReset);
    }));
    rig.Frames(1);
    Vec3 reset;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, reset));
    CHECK(ClothSimDistance(reset, ClothSimFreeRest) < ClothSimNear);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
    CHECK(rig.HasSimulation(mesh));

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetClothGeometryScale(2.0f));
        c.SetClothTeleportMode(ClothTeleportMode::HardReset);
    }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.HasSimulation(mesh));
    CHECK(rig.Position(mesh, ClothSimFreeVertex, reset));
}

// GetCurrentClothingData: 기다림이 꺼져 있으면 빈 span을 주고 waitForParallelClothTask를 켠다.
TEST(SkeletalMeshClothSim_CurrentDataRequiresWait) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(!c.WaitsForParallelClothTask());
        CHECK(c.GetCurrentClothingData().IsEmpty());
        CHECK(c.WaitsForParallelClothTask());
        CHECK(c.GetCurrentClothingData().Size() == 1);
    }));
}

// hitch 식(4.3절): 자르기 전 delta가 최대 × 배수보다 크면 Teleport(같음은 아님, 더 센 모드는
// 그대로), 관성 비율은 min(delta, 최대) / delta 배, CVar 상한은 [0, 1]로 자른다.
TEST(SkeletalMeshClothSim_HitchMath) {
    constexpr float maxDelta = 1.0f / 30.0f;
    constexpr float multiplier = 1.5f;
    const float boundary = maxDelta * multiplier;
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::None, boundary, maxDelta, multiplier) ==
          ClothTeleportMode::None);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::None, 0.1f, maxDelta, multiplier) ==
          ClothTeleportMode::Teleport);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::TeleportAndReset, 0.1f, maxDelta, multiplier) ==
          ClothTeleportMode::TeleportAndReset);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::HardReset, 0.0f, maxDelta, multiplier) ==
          ClothTeleportMode::HardReset);

    const float frame = 1.0f / 60.0f;
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, frame, maxDelta) == 1.0f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, 0.1f, maxDelta) ==
          1.0f * maxDelta / 0.1f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 0.5f, frame, maxDelta) == 0.5f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 0.75f, 2.0f, frame, maxDelta) == 0.75f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::Teleport, 1.0f, 1.0f, frame, maxDelta) ==
          0.0f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, 0.0f, maxDelta) == 0.0f);
}

// 세 갈래(worker·CVar 0 바로 진행·scheduler 없음)와 제출 실패(꽉 찬 scheduler — Warning 뒤 바로
// 진행)의 결과가 비트 단위로 같다(13.3.12절 — CXD36).
TEST(SkeletalMeshClothSim_WorkerPathsMatch) {
    Vec3 inlineRun[ClothSimVertices];
    REQUIRE(ClothSimRunScene(nullptr, true, inlineRun));
    CHECK(ClothSimDistance(inlineRun[ClothSimFreeVertex], ClothSimFreeRest) > ClothSimFar);

    SystemAllocator schedulerAllocator;
    Vec3 workerRun[ClothSimVertices];
    Vec3 directRun[ClothSimVertices];
    {
        WorkerScheduler scheduler(schedulerAllocator);
        REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
        CHECK(ClothSimRunScene(&scheduler, true, workerRun));
        CHECK(ClothSimRunScene(&scheduler, false, directRun));
        CHECK(scheduler.Shutdown());
    }

    Vec3 refusedRun[ClothSimVertices];
    {
        WorkerScheduler scheduler(schedulerAllocator);
        REQUIRE(scheduler.Start(
            ClothSimSchedulerConfig(ClothSimSaturatedInFlight, ClothSimSaturatedWorkers)));
        auto occupied = scheduler.TryCreateEvent();
        REQUIRE(occupied);
        CHECK(ClothSimRunScene(&scheduler, true, refusedRun, &occupied.Value()));
        CHECK(scheduler.Shutdown());
    }

    CHECK(ClothSimSame(inlineRun, workerRun));
    CHECK(ClothSimSame(inlineRun, directRun));
    CHECK(ClothSimSame(inlineRun, refusedRun));
}

// 결과는 합류 자리에서만 바뀐다(13.3.12절): 기다림 꺼짐이면 LateUpdate가 앞 프레임 결과를 보고
// 프레임 뒤(2번 항목 합류)에 새 결과다. 기다림 켬이면 1번 항목에 선행을 건 PostPhysics 관찰이 이미
// 새 결과를 본다. worker 갈래와 scheduler 없는 갈래가 같다.
TEST(SkeletalMeshClothSim_WritebackAtJoin) {
    SystemAllocator schedulerAllocator;
    WorkerScheduler scheduler(schedulerAllocator);
    REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
    WorkerScheduler* const schedulers[] = {&scheduler, nullptr};
    for (WorkerScheduler* used : schedulers) {
        ClothSimRig rig(true, used);
        REQUIRE(rig.ready);
        ClothSimProbe probe;
        probe.mesh = rig.AddMesh(ClothSimAllLods);
        REQUIRE(!probe.mesh.IsNull());
        probe.late = ClothSimPeekFree;
        REQUIRE(rig.AddObserver(probe));
        rig.Frames(ClothSimFirstResultFrames);

        Vec3 before;
        CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(ClothSimPeek(c, ClothSimFreeVertex, before));
        }));
        for (int frame = 0; frame < ClothSimObservedFrames; ++frame) {
            rig.Frames(1);
            Vec3 after;
            CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
                CHECK(!c.WaitsForParallelClothTask());
                CHECK(ClothSimPeek(c, ClothSimFreeVertex, after));
            }));
            REQUIRE(probe.found);
            CHECK(probe.position == before);
            CHECK(!(after == before));
            before = after;
        }

        // 기다림 켬: PostPhysics 관찰이 이번 프레임 결과를 본다(다음 프레임부터 1번이 합류).
        CHECK(rig.With(probe.mesh, [](SkeletalMeshComponent& c) noexcept {
            c.SetWaitForParallelClothTask(true);
        }));
        rig.Frames(1);
        probe.late = nullptr;
        probe.post = ClothSimPeekFree;
        for (int frame = 0; frame < ClothSimObservedFrames; ++frame) {
            rig.Frames(1);
            Vec3 after;
            REQUIRE(rig.Position(probe.mesh, ClothSimFreeVertex, after));
            REQUIRE(probe.found);
            CHECK(probe.position == after);
        }
    }

    CHECK(scheduler.Shutdown());
}

// 합류 항목 등록(13.3.12절): 1번은 0번과 같이, 2번은 기다림 꺼짐일 때만. GetCurrentClothingData가
// 켠 기다림과 CVar wait_for_task는 다음 판정에서 2번을 해제하고, 끄면 다시 등록한다. 주 Tick을
// 끄면 셋 다 해제된다.
TEST(SkeletalMeshClothSim_JoinTickRegistration) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    World& world = *rig.fixture.world;
    const auto registered = [&](uint8 function) noexcept {
        return world.IsTickFunctionRegistered(mesh, function);
    };
    rig.Frames(1);
    CHECK(registered(SkeletalMeshComponent::ClothStartTickFunction));
    CHECK(registered(SkeletalMeshComponent::ClothPhysicsTickFunction));
    CHECK(registered(SkeletalMeshComponent::ClothEndTickFunction));

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetCurrentClothingData().IsEmpty());
    }));
    rig.Frames(1);
    CHECK(registered(SkeletalMeshComponent::ClothPhysicsTickFunction));
    CHECK(!registered(SkeletalMeshComponent::ClothEndTickFunction));

    CHECK(rig.With(
        mesh, [](SkeletalMeshComponent& c) noexcept { c.SetWaitForParallelClothTask(false); }));
    rig.Frames(1);
    CHECK(registered(SkeletalMeshComponent::ClothEndTickFunction));

    REQUIRE(rig.settings.Assign(ClothSimWaitName, "true"));
    rig.Frames(1);
    CHECK(!registered(SkeletalMeshComponent::ClothEndTickFunction));
    REQUIRE(rig.settings.Assign(ClothSimWaitName, "false"));
    rig.Frames(1);
    CHECK(registered(SkeletalMeshComponent::ClothEndTickFunction));

    CHECK(
        rig.With(mesh, [](SkeletalMeshComponent& c) noexcept { CHECK(c.SetTickEnabled(false)); }));
    CHECK(!registered(SkeletalMeshComponent::ClothStartTickFunction));
    CHECK(!registered(SkeletalMeshComponent::ClothPhysicsTickFunction));
    CHECK(!registered(SkeletalMeshComponent::ClothEndTickFunction));
}

// 물리 섞기 중(end physics 등록)이면 1번 항목이 end physics 뒤 pose로 시작한다(CXD14): arm에
// 붙은 고정 정점 결과가 섞기로 떨어진 arm 위치와 같다(PrePhysics 시작이면 애니메이션 쉼 위치다).
// arm body가 매달리지 않고 떨어지게 constraint 없는 physics asset을 쓴다.
TEST(SkeletalMeshClothSim_PhysicsBlendStartsAfterEndPhysics) {
    ragdoll_test_support::Ragdoll rig;
    REQUIRE(rig.ready);
    auto shared = rig.assets.ReadWithLods(
        rig.fixture.allocator, ClothSimLods, 0, {}, false, ClothSimAllLods,
        rig.MakePhysics(BodyCollisionResponse::Enabled, false), ClothSimArmBone);
    REQUIRE(shared);
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(actor);
    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.SetWaitForParallelClothTask(true);
        return c.SetSkinnedAsset(rig.hero).IsOk() &&
               c.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk();
    }));
    int finalized = 0;
    REQUIRE(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        return c
            .RegisterOnBoneTransformsFinalized(
                Delegate<void()>::CreateLambda([&finalized]() noexcept { ++finalized; }))
            .IsOk();
    }));
    rig.Frames(ClothSimBlendFrames - 1);
    // 미룬 마무리(end physics)도 pose 확정 알림을 프레임마다 한 번 낸다(13.4.2절 2).
    const int finalizedBefore = finalized;
    rig.Frames(1);
    CHECK(finalized == finalizedBefore + 1);
    rig.Inspect(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.IsEndPhysicsRegistered());
        CHECK(c.HasClothingSimulation());
        const Span<const Transform3f> bones = c.ComponentSpaceTransforms();
        REQUIRE(bones.Size() > ClothSimArmBone);
        auto expected = bones[0].TryInverseTransformPoint(
            bones[ClothSimArmBone].TransformPoint(ClothSimArmLocal));
        REQUIRE(expected);
        Vec3 pinned;
        REQUIRE(c.GetClothSimulatedPosition(0, ClothSimArmVertex, pinned));
        CHECK(ClothSimDistance(pinned, expected.Value()) < ClothSimBlendTolerance);
        CHECK(ClothSimDistance(expected.Value(), ClothSimArmRest) > ClothSimBlendMoved);
    });
}

// 진행 중 지우기·기다림(13.3.12절 합류 자리): LateUpdate(작업 진행 중)에서 다시 만들기·메시
// 교체를 해도 합류 뒤 인스턴스가 바뀌어 계속 진행하고, WaitForExistingParallelClothSimulation은
// 바로 이번 프레임 결과를 되돌린다(프레임 끝 값과 같다).
TEST(SkeletalMeshClothSim_JoinWhilePending) {
    SystemAllocator schedulerAllocator;
    WorkerScheduler scheduler(schedulerAllocator);
    REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
    {
        ClothSimRig rig(true, &scheduler);
        REQUIRE(rig.ready);
        ClothSimProbe probe;
        probe.mesh = rig.AddMesh(ClothSimAllLods);
        REQUIRE(!probe.mesh.IsNull());
        // 교체할 메시 사본은 프레임 전에 읽어 둔다(LateUpdate에서는 넣기만 한다).
        SharedPtr<const SkinnedMeshShared> swapped = rig.assets.ReadWithLods(
            rig.fixture.allocator, ClothSimLods, 0, {}, false, ClothSimAllLods);
        REQUIRE(swapped);
        probe.context = &swapped;
        probe.late = [](World& world, ClothSimProbe& p) noexcept {
            ++p.calls;
            if (p.action == ClothSimActionRecreate) {
                CHECK(world.With<SkeletalMeshComponent>(
                    p.mesh, [](SkeletalMeshComponent& c) noexcept {
                        return c.RecreateClothingActors().IsOk() && c.HasClothingSimulation();
                    }));
            } else if (p.action == ClothSimActionSwapMesh) {
                const SharedPtr<const SkinnedMeshShared>& shared =
                    *static_cast<const SharedPtr<const SkinnedMeshShared>*>(p.context);
                CHECK(world.With<SkeletalMeshComponent>(
                    p.mesh, [&](SkeletalMeshComponent& c) noexcept {
                        return c.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk() &&
                               c.HasClothingSimulation();
                    }));
            } else if (p.action == ClothSimActionWait) {
                CHECK(world.With<SkeletalMeshComponent>(
                    p.mesh, [&](SkeletalMeshComponent& c) noexcept {
                        c.WaitForExistingParallelClothSimulation();
                        p.found = ClothSimPeek(c, ClothSimFreeVertex, p.position);
                        return true;
                    }));
            }

            p.action = ClothSimActionNone;
        };
        REQUIRE(rig.AddObserver(probe));
        rig.Frames(ClothSimFirstResultFrames);

        // 늘어진 뒤 다시 만들면 새 solver가 skin pose에서 시작해 결과가 바뀐다.
        rig.Frames(ClothSimHangFrames);
        const int actions[] = {ClothSimActionRecreate, ClothSimActionSwapMesh};
        for (const int action : actions) {
            Vec3 before;
            CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
                CHECK(ClothSimPeek(c, ClothSimFreeVertex, before));
            }));
            probe.action = action;
            rig.Frames(1);
            CHECK(probe.action == ClothSimActionNone);
            CHECK(rig.HasSimulation(probe.mesh));
            rig.Frames(ClothSimFirstResultFrames);
            Vec3 after;
            CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
                CHECK(ClothSimPeek(c, ClothSimFreeVertex, after));
            }));
            CHECK(ClothSimDistance(after, ClothSimFreeRest) <
                  ClothSimDistance(before, ClothSimFreeRest));
            rig.Frames(ClothSimHangFrames);
        }

        probe.action = ClothSimActionWait;
        rig.Frames(1);
        REQUIRE(probe.found);
        Vec3 end;
        CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(ClothSimPeek(c, ClothSimFreeVertex, end));
        }));
        CHECK(probe.position == end);
    }

    CHECK(scheduler.Shutdown());
}

// 시작 뒤 주 Tick을 끄면 합류 항목이 해제되어 작업이 프레임을 넘어 남는다(결과는 그대로). 다시
// 켜면 다음 시작이 먼저 합류하고 진행을 잇는다(13.3.12절 등록).
TEST(SkeletalMeshClothSim_PendingAcrossFrames) {
    SystemAllocator schedulerAllocator;
    WorkerScheduler scheduler(schedulerAllocator);
    REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
    {
        ClothSimRig rig(true, &scheduler);
        REQUIRE(rig.ready);
        ClothSimProbe probe;
        probe.mesh = rig.AddMesh(ClothSimAllLods);
        REQUIRE(!probe.mesh.IsNull());
        REQUIRE(rig.AddObserver(probe));
        rig.Frames(ClothSimFirstResultFrames);

        probe.late = [](World& world, ClothSimProbe& p) noexcept {
            ClothSimPeekFree(world, p);
            CHECK(world.With<SkeletalMeshComponent>(p.mesh, [](SkeletalMeshComponent& c) noexcept {
                return c.SetTickEnabled(false).IsOk();
            }));
            p.late = nullptr;
        };
        rig.Frames(1);
        REQUIRE(probe.found);
        for (int frame = 0; frame < ClothSimHeldFrames; ++frame) {
            Vec3 held;
            CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
                CHECK(ClothSimPeek(c, ClothSimFreeVertex, held));
            }));
            CHECK(held == probe.position);
            rig.Frames(1);
        }

        CHECK(rig.With(probe.mesh,
                       [](SkeletalMeshComponent& c) noexcept { CHECK(c.SetTickEnabled(true)); }));
        rig.Frames(ClothSimFirstResultFrames);
        Vec3 resumed;
        CHECK(rig.With(probe.mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(ClothSimPeek(c, ClothSimFreeVertex, resumed));
        }));
        CHECK(resumed.z < probe.position.z);
    }

    CHECK(scheduler.Shutdown());
}

// --- CX7c1 충돌 원천·다시 모으기(13.4절) ---

namespace {

constexpr StringView ClothSimTransformTeleportName = "physics.cloth.transform_teleport";
// 원천 컴포넌트 위치(cm), 옮긴 위치, 천을 옮기는 거리, 원천 구 반경이다.
constexpr double ClothSimSourceX = 100.0;
constexpr double ClothSimSourceMovedX = 200.0;
constexpr double ClothSimClothMovedX = 50.0;
constexpr float ClothSimSourceRadius = 5.0f;
// 시험 메시 arm 뼈의 기준 위치(루트 공간 x, cm)다.
constexpr double ClothSimArmX = 10.0;
// 자기 원천 구 중심과 자기 원천 시험의 천 위치(cm)다.
const Vec3d ClothSimSelfCenter(0.0, 0.0, 1.0);
constexpr double ClothSimSelfX = 30.0;
constexpr double ClothSimSelfScale = 2.0;
// 끝에서 끝 시험: 자유 정점이 늘어지는 자리 아래 구(원천 루트 공간 = 천 컴포넌트 공간)다.
const Vec3d ClothSimPushCenter(10.0, 10.0, -8.0);
constexpr float ClothSimPushRadius = 6.0f;
// 알림 시험의 프레임 수다.
constexpr int ClothSimNoticeFrames = 3;
constexpr double ClothSimPositionTolerance = 1.0e-6;

// bone 뼈에 center·radius 구 하나를 둔 원천 physics asset 사본이다(원천 몸만 채운다).
SharedPtr<const PhysicsAssetShared> ClothSimSourceAsset(SkinnedAssets& assets, Allocator& allocator,
                                                        StringView bone, const Vec3d& center,
                                                        float radius) noexcept {
    auto made = SharedPtr<PhysicsAssetShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    ClothCollisionSourceBodies& bodies = made.Value()->clothCollisionSource;
    ClothCollisionSphere sphere;
    sphere.bone = 0;
    sphere.radius = radius;
    sphere.localPosition = center;
    if (!bodies.boneNames.TryPushBack(assets.Intern(bone)) ||
        !bodies.shapes.spheres.TryPushBack(sphere)) {
        return {};
    }

    return SharedPtr<const PhysicsAssetShared>(Move(made.Value()));
}

// 외부 목록 구 index 위치를 out에 쓰고 구 수를 돌려준다(인스턴스가 없으면 0).
usize ClothSimExternalSphere(ClothSimRig& rig, ObjectHandle mesh, usize index,
                             Vec3d& out) noexcept {
    usize count = 0;
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        if (external != nullptr) {
            count = external->spheres.Size();
            if (index < count) {
                out = external->spheres[index].localPosition;
            }
        }
    }));
    return count;
}

// mesh를 (x, 0, 0)으로 옮긴다(회전 항등).
void ClothSimPlace(ClothSimRig& rig, ObjectHandle mesh, double x) noexcept {
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetWorldLocationAndRotation(Vec3d(x, 0.0, 0.0), Quatd::Identity()));
    }));
}

bool ClothSimFailsWith(const Result<void>& result, ErrorCode code) noexcept {
    return !result && result.Error() == code;
}

// 천을 hang 프레임 늘어뜨린 뒤 자유 정점 위치다. withSource면 같은 자리의 천 없는 메시가 자유 정점
// 아래 구로 원천이 된다.
bool ClothSimHangOver(WorkerScheduler* scheduler, bool withSource, Vec3& out) noexcept {
    ClothSimRig rig(true, scheduler);
    if (!rig.ready) {
        return false;
    }

    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    if (mesh.IsNull() || body.IsNull()) {
        return false;
    }

    if (withSource) {
        auto asset = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root",
                                         ClothSimPushCenter, ClothSimPushRadius);
        bool added = false;
        CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
            added = c.AddClothCollisionSource(body, asset).IsOk();
        }));
        if (!added) {
            return false;
        }
    }

    rig.Frames(ClothSimHangFrames);
    return rig.Position(mesh, ClothSimFreeVertex, out);
}

} // namespace

// 원천 구가 외부 목록에 원천 → 천 변환(13.4.5절)으로 들어간다: 같은 쌍은 항목 하나, 다른 asset은
// 등록 차례로 덧붙인다. 천이 서 있어도 원천의 pose 확정 알림이 같은 프레임에 다시 모으고(선행),
// 천이 움직이면 천 공간 값이 바뀐다.
TEST(SkeletalMeshClothSim_SourceGathered) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    REQUIRE(!mesh.IsNull() && !body.IsNull());
    ClothSimPlace(rig, body, ClothSimSourceX);
    auto first = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root", Vec3d::Zero(),
                                     ClothSimSourceRadius);
    auto second = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "arm", Vec3d::Zero(),
                                      ClothSimSourceRadius);
    REQUIRE(first && second);
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, first));
        CHECK(c.AddClothCollisionSource(body, first));
        CHECK(c.ClothCollisionSourceCount() == 1);
        CHECK(c.AddClothCollisionSource(body, second));
        CHECK(c.ClothCollisionSourceCount() == 2);
    }));
    rig.Frames(ClothSimFirstResultFrames);
    Vec3d sphere;
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 2);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceX, 0.0, 0.0), ClothSimPositionTolerance));
    CHECK(ClothSimExternalSphere(rig, mesh, 1, sphere) == 2);
    CHECK(
        sphere.Equals(Vec3d(ClothSimSourceX + ClothSimArmX, 0.0, 0.0), ClothSimPositionTolerance));

    ClothSimPlace(rig, body, ClothSimSourceMovedX);
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 2);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceMovedX, 0.0, 0.0), ClothSimPositionTolerance));

    ClothSimPlace(rig, mesh, ClothSimClothMovedX);
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 2);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceMovedX - ClothSimClothMovedX, 0.0, 0.0),
                        ClothSimPositionTolerance));

    // 원천 메시를 새 로드 사본으로 바꾸면 다음 모으기가 다시 묶는다(13.4.4절).
    REQUIRE(rig.Apply(body, 0));
    ClothSimPlace(rig, body, ClothSimSourceX);
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 1, sphere) == 2);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceX + ClothSimArmX - ClothSimClothMovedX, 0.0, 0.0),
                        ClothSimPositionTolerance));
}

// API 오류(상태 그대로), 자기 원천의 항등 K, 선행(13.4.3절 — 원천 Tick → 천 시작 간선이 있으면
// 반대 사용자 간선이 순환이다): RemoveClothCollisionSource는 남은 항목이 없을 때만 떼고 자기 원천은
// 기본 선행을 남기며, Remove·Reset은 항목을 지운다.
TEST(SkeletalMeshClothSim_SourceApiAndPrerequisite) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(!mesh.IsNull() && !body.IsNull() && actor);
    ClothSimPlace(rig, mesh, ClothSimSelfX);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetRelativeScale(Vec3d(ClothSimSelfScale, ClothSimSelfScale, ClothSimSelfScale)));
    }));
    auto asset = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root", ClothSimSelfCenter,
                                     ClothSimSourceRadius);
    auto other = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "arm", Vec3d::Zero(),
                                     ClothSimSourceRadius);
    REQUIRE(asset && other);
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(ClothSimFailsWith(c.AddClothCollisionSource(ObjectHandle{}, asset),
                                ErrorCode::InvalidArgument));
        CHECK(ClothSimFailsWith(c.AddClothCollisionSource(body, {}), ErrorCode::InvalidArgument));
        CHECK(ClothSimFailsWith(c.AddClothCollisionSource(actor.Value(), asset),
                                ErrorCode::InvalidArgument));
        CHECK(c.ClothCollisionSourceCount() == 0);
        CHECK(c.AddClothCollisionSource(c.Handle(), asset));
        CHECK(c.AddClothCollisionSource(body, asset));
        CHECK(c.AddClothCollisionSource(body, other));
    }));
    rig.Frames(ClothSimFirstResultFrames);
    // 자기 원천은 항등 K라 천 위치·scale과 무관하다(11.7.6절 같은 컴포넌트 갈래). 다른 원천은 천
    // 외부 충돌 공간 값이다(천 scale을 뺀다 — UE RemoveScaling).
    Vec3d sphere;
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 3);
    CHECK(sphere.Equals(ClothSimSelfCenter, ClothSimPositionTolerance));
    CHECK(ClothSimExternalSphere(rig, mesh, 1, sphere) == 3);
    CHECK(sphere.Equals(ClothSimSelfCenter - Vec3d(ClothSimSelfX, 0.0, 0.0),
                        ClothSimPositionTolerance));

    World& world = *rig.fixture.world;
    const TickPoint clothStart{mesh,
                               TickFunctionHook(SkeletalMeshComponent::ClothStartTickFunction)};
    const TickPoint bodyTick{body, TickHook::Update};
    const TickPoint meshTick{mesh, TickHook::Update};
    auto reversed = [&]() noexcept {
        auto added = world.AddTickPrerequisite(bodyTick, clothStart);
        if (added) {
            CHECK(world.RemoveTickPrerequisite(bodyTick, clothStart));
            return false;
        }

        return added.Error() == ErrorCode::CycleDetected;
    };
    auto selfOrdered = [&]() noexcept {
        auto added = world.AddTickPrerequisite(meshTick, clothStart);
        return !added && added.Error() == ErrorCode::CycleDetected;
    };
    CHECK(reversed());
    CHECK(selfOrdered());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.RemoveClothCollisionSource(c.Handle(), asset);
        c.RemoveClothCollisionSource(body, {});
        c.RemoveClothCollisionSource(body, asset);
        CHECK(c.ClothCollisionSourceCount() == 1);
    }));
    CHECK(reversed());
    CHECK(selfOrdered());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.RemoveClothCollisionSource(body, other);
        CHECK(c.ClothCollisionSourceCount() == 0);
    }));
    CHECK(!reversed());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, asset));
        CHECK(c.AddClothCollisionSource(body, other));
    }));
    CHECK(reversed());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.RemoveClothCollisionSources(body);
        CHECK(c.ClothCollisionSourceCount() == 0);
    }));
    CHECK(!reversed());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, asset));
        CHECK(c.AddClothCollisionSource(c.Handle(), asset));
    }));
    CHECK(reversed());
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.ResetClothCollisionSources();
        CHECK(c.ClothCollisionSourceCount() == 0);
    }));
    CHECK(!reversed());
    CHECK(selfOrdered());
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 0);
}

// 사라진 원천은 건너뛰고 다음 Remove가 정리한다. 천이 먼저 사라져도 원천은 계속 돈다(약한 칸 —
// CXD40).
TEST(SkeletalMeshClothSim_SourceLifetime) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    const ObjectHandle orphanCloth = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle survivor = rig.AddMesh(0);
    REQUIRE(!mesh.IsNull() && !body.IsNull() && !orphanCloth.IsNull() && !survivor.IsNull());
    auto asset = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root", Vec3d::Zero(),
                                     ClothSimSourceRadius);
    REQUIRE(asset);
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, asset));
    }));
    CHECK(rig.With(orphanCloth, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(survivor, asset));
    }));
    rig.Frames(ClothSimFirstResultFrames);
    Vec3d sphere;
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 1);

    CHECK(rig.fixture.world->DestroyComponent(body));
    CHECK(rig.fixture.world->DestroyComponent(orphanCloth));
    // 파괴는 요청이라 프레임 뒤 처리된다. 사라진 원천은 알리지 않으므로 천을 옮겨 다시 모은다.
    rig.Frames(1);
    ClothSimPlace(rig, mesh, ClothSimClothMovedX);
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 0);
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.ClothCollisionSourceCount() == 1);
        c.RemoveClothCollisionSources(survivor);
        CHECK(c.ClothCollisionSourceCount() == 0);
    }));
}

// follower 원천은 알리지 않아 서 있는 천은 다시 모으지 않는다(UE와 같은 한계 — 13.4.2절).
// 다시 만든 인스턴스는 다음 진행 전에 모으고(CXD42), forceCollisionUpdate는 매 프레임 모은다.
TEST(SkeletalMeshClothSim_SourceFollowerAndForce) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    const ObjectHandle leader = rig.AddMesh(0);
    REQUIRE(!mesh.IsNull() && !body.IsNull() && !leader.IsNull());
    auto asset = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root", Vec3d::Zero(),
                                     ClothSimSourceRadius);
    REQUIRE(asset);
    CHECK(rig.With(
        body, [&](SkeletalMeshComponent& c) noexcept { CHECK(c.SetLeaderPoseComponent(leader)); }));
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, asset));
    }));
    rig.Frames(ClothSimFirstResultFrames);
    Vec3d sphere;
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 1);
    CHECK(sphere.Equals(Vec3d::Zero(), ClothSimPositionTolerance));

    ClothSimPlace(rig, body, ClothSimSourceX);
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 1);
    CHECK(sphere.Equals(Vec3d::Zero(), ClothSimPositionTolerance));

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.RecreateClothingActors());
        REQUIRE(c.GetClothExternalCollisions() != nullptr);
        CHECK(c.GetClothExternalCollisions()->spheres.IsEmpty());
    }));
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 1);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceX, 0.0, 0.0), ClothSimPositionTolerance));

    CHECK(
        rig.With(mesh, [](SkeletalMeshComponent& c) noexcept { c.SetForceCollisionUpdate(true); }));
    ClothSimPlace(rig, body, ClothSimSourceMovedX);
    rig.Frames(1);
    CHECK(ClothSimExternalSphere(rig, mesh, 0, sphere) == 1);
    CHECK(sphere.Equals(Vec3d(ClothSimSourceMovedX, 0.0, 0.0), ClothSimPositionTolerance));
}

// ResetPhysics 이동은 표지 teleport로 다음 진행을 TeleportAndReset으로 올려 자유 정점이 기준
// 근처로 돌아가고, TeleportPhysics 이동은 Teleport로 올려 늘어지던 움직임만 이어 간다(이동만큼
// 뒤처지지 않는다). CVar physics.cloth.transform_teleport 0이면 올리지 않아 뒤처진다(13.4.1절).
// 거리 문턱은 모두 끈다.
TEST(SkeletalMeshClothSim_TransformTeleport) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle teleported = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle shifted = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle dragged = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!teleported.IsNull() && !shifted.IsNull() && !dragged.IsNull());
    const ObjectHandle meshes[] = {teleported, shifted, dragged};
    for (const ObjectHandle mesh : meshes) {
        CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetTeleportDistanceThreshold(0.0f));
        }));
    }

    rig.Frames(2);
    auto move = [&](ObjectHandle mesh, TeleportMode mode) noexcept {
        MoveOptions options;
        options.teleport = mode;
        CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(c.MoveComponent(Vec3d(ClothSimJump, 0.0, 0.0), Quatd::Identity(), false, nullptr,
                                  options));
        }));
    };
    move(teleported, TeleportMode::ResetPhysics);
    move(shifted, TeleportMode::TeleportPhysics);
    REQUIRE(rig.settings.Assign(ClothSimTransformTeleportName, "false"));
    move(dragged, TeleportMode::ResetPhysics);
    rig.Frames(1);
    Vec3 near;
    Vec3 kept;
    Vec3 far;
    REQUIRE(rig.Position(teleported, ClothSimFreeVertex, near));
    REQUIRE(rig.Position(shifted, ClothSimFreeVertex, kept));
    REQUIRE(rig.Position(dragged, ClothSimFreeVertex, far));
    CHECK(ClothSimDistance(near, ClothSimFreeRest) < ClothSimNear);
    CHECK(ClothSimDistance(kept, ClothSimFreeRest) < ClothSimFar);
    // Teleport는 reset하지 않으므로 기준 위치로 돌아가지 않는다(TeleportAndReset과 다르다).
    CHECK(ClothSimDistance(kept, ClothSimFreeRest) > ClothSimNear);
    CHECK(ClothSimDistance(far, ClothSimFreeRest) > ClothSimFar);
}

// pose 확정 알림(13.4.2절): Tick마다 한 번, follower는 내지 않고, 빈 delegate는 InvalidArgument,
// Unregister 뒤에는 부르지 않는다.
TEST(SkeletalMeshClothSim_BoneTransformsFinalized) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle body = rig.AddMesh(0);
    const ObjectHandle leader = rig.AddMesh(0);
    REQUIRE(!body.IsNull() && !leader.IsNull());
    int calls = 0;
    DelegateHandle handle;
    CHECK(rig.With(body, [&](SkeletalMeshComponent& c) noexcept {
        auto empty = c.RegisterOnBoneTransformsFinalized(Delegate<void()>());
        CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
        auto added = c.RegisterOnBoneTransformsFinalized(
            Delegate<void()>::CreateLambda([&calls]() noexcept { ++calls; }));
        REQUIRE(added);
        handle = added.Value();
    }));
    rig.Frames(1);
    int before = calls;
    rig.Frames(ClothSimNoticeFrames);
    CHECK(calls - before == ClothSimNoticeFrames);

    CHECK(rig.With(
        body, [&](SkeletalMeshComponent& c) noexcept { CHECK(c.SetLeaderPoseComponent(leader)); }));
    before = calls;
    rig.Frames(ClothSimNoticeFrames);
    CHECK(calls == before);

    CHECK(rig.With(body, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetLeaderPoseComponent(ObjectHandle{}));
        CHECK(c.UnregisterOnBoneTransformsFinalized(handle));
        CHECK(!c.UnregisterOnBoneTransformsFinalized(handle));
    }));
    before = calls;
    rig.Frames(ClothSimNoticeFrames);
    CHECK(calls == before);
}

// 끝에서 끝: 원천 구가 늘어지는 자유 정점을 받쳐 원천 없음과 위치가 다르고(위에 머문다), worker
// 갈래와 scheduler 없는 갈래가 bit 같다.
TEST(SkeletalMeshClothSim_SourcePushesCloth) {
    Vec3 free;
    REQUIRE(ClothSimHangOver(nullptr, false, free));
    Vec3 held;
    REQUIRE(ClothSimHangOver(nullptr, true, held));
    CHECK(held.z > free.z + ClothSimFar);

    SystemAllocator schedulerAllocator;
    Vec3 worker;
    {
        WorkerScheduler scheduler(schedulerAllocator);
        REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
        CHECK(ClothSimHangOver(&scheduler, true, worker));
        CHECK(scheduler.Shutdown());
    }

    CHECK(worker.x == held.x && worker.y == held.y && worker.z == held.z);
}

// --- CX7c2a 환경 충돌(13.4.7절) ---

namespace {

constexpr StringView ClothEnvThicknessName = "physics.cloth.environment_thickness";
constexpr StringView ClothEnvMaxShapesName = "physics.cloth.environment_max_shapes";
// 환경 형상 값(cm)이다. 모두 천 bounds(기준 자세 z = 0)에서 padding 안이다.
const Vec3d ClothEnvSphereCenter(3.0, 4.0, -2.0);
constexpr float ClothEnvSphereRadius = 5.0f;
const Vec3d ClothEnvBoxCenter(1.0, 2.0, -3.0);
const Vec3d ClothEnvBoxExtent(4.0, 4.0, 2.0);
const Vec3d ClothEnvCapsuleCenter(0.0, 0.0, -5.0);
constexpr float ClothEnvCapsuleRadius = 2.0f;
constexpr float ClothEnvCapsuleHalfHeight = 6.0f;
// 캡슐 구 중심은 중심 ± (반높이 − 반경)이다.
constexpr double ClothEnvCapsuleHalfSegment = 4.0;
// padding 밖(아래 100 cm)이다.
const Vec3d ClothEnvFarCenter(0.0, 0.0, -100.0);
constexpr double ClothEnvTolerance = 1.0e-4;
constexpr float ClothEnvThickness = 0.5f;
// 끝에서 끝: 자유 정점 아래 상자(윗면 z = −1, 두께 2를 더하면 기준 자세 위)다.
const Vec3d ClothEnvFloorCenter(10.0, 10.0, -5.0);
const Vec3d ClothEnvFloorExtent(4.0, 4.0, 4.0);

// center에 놓은 질의·물리 충돌 형상 컴포넌트다(object type은 objectType). configure가 크기를 둔다.
template <class T, class Configure>
ObjectHandle ClothEnvAddShape(ClothSimRig& rig, const Vec3d& center, CollisionChannel objectType,
                              Configure&& configure) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = world.AddComponent<T>(actor.Value());
    if (!added) {
        return {};
    }

    bool configured = false;
    (void)world.With<T>(added.Value(), [&](T& shape) noexcept {
        configured = configure(shape) &&
                     shape.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
                     shape.SetCollisionObjectType(objectType).IsOk() &&
                     shape.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk() &&
                     shape.SetWorldLocationAndRotation(center, Quatd()).IsOk();
    });
    return configured ? added.Value() : ObjectHandle{};
}

ObjectHandle
ClothEnvAddSphere(ClothSimRig& rig, const Vec3d& center,
                  CollisionChannel objectType = CollisionChannel::WorldStatic) noexcept {
    return ClothEnvAddShape<SphereComponent>(
        rig, center, objectType, [](SphereComponent& sphere) noexcept {
            return sphere.SetSphereRadius(ClothEnvSphereRadius).IsOk();
        });
}

ObjectHandle ClothEnvAddBox(ClothSimRig& rig, const Vec3d& center, const Vec3d& extent) noexcept {
    return ClothEnvAddShape<BoxComponent>(
        rig, center, CollisionChannel::WorldStatic,
        [&](BoxComponent& box) noexcept { return box.SetBoxExtent(extent).IsOk(); });
}

ObjectHandle ClothEnvAddCapsule(ClothSimRig& rig) noexcept {
    return ClothEnvAddShape<CapsuleComponent>(
        rig, ClothEnvCapsuleCenter, CollisionChannel::WorldStatic,
        [](CapsuleComponent& capsule) noexcept {
            return capsule.SetCapsuleSize(ClothEnvCapsuleRadius, ClothEnvCapsuleHalfHeight).IsOk();
        });
}

// 외부 목록의 구·상자·연결 수다(인스턴스가 없으면 모두 0).
struct ClothEnvCounts {
    usize spheres = 0;
    usize boxes = 0;
    usize connections = 0;
};

ClothEnvCounts ClothEnvCount(ClothSimRig& rig, ObjectHandle mesh) noexcept {
    ClothEnvCounts counts;
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        if (external != nullptr) {
            counts.spheres = external->spheres.Size();
            counts.boxes = external->boxes.Size();
            counts.connections = external->connections.Size();
        }
    }));
    return counts;
}

// 외부 목록에 center·radius 구가 있으면 그 번호, 없으면 −1이다.
int32 ClothEnvFindSphere(const ClothCollisionData& external, const Vec3d& center,
                         float radius) noexcept {
    for (usize index = 0; index < external.spheres.Size(); ++index) {
        const ClothCollisionSphere& sphere = external.spheres[index];
        if (sphere.bone == -1 && sphere.radius == radius &&
            sphere.localPosition.Equals(center, ClothEnvTolerance)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 천을 hang 프레임 늘어뜨린 뒤 자유 정점 위치다. withFloor면 자유 정점 아래 WorldStatic 상자가
// 있다.
bool ClothEnvHangOver(bool withFloor, Vec3& out) noexcept {
    ClothSimRig rig;
    if (!rig.ready) {
        return false;
    }

    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    if (mesh.IsNull() ||
        (withFloor && ClothEnvAddBox(rig, ClothEnvFloorCenter, ClothEnvFloorExtent).IsNull())) {
        return false;
    }

    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    rig.Frames(ClothSimHangFrames);
    return rig.Position(mesh, ClothSimFreeVertex, out);
}

} // namespace

// 형상 컴포넌트(구·상자·캡슐 — UE ShapeBodySetup 원소 하나)가 11.7.7절 식 값으로 외부 목록에
// 들어간다(천·형상 모두 scale 1·회전 항등이라 값이 정확하다). WorldDynamic과 padding 밖은 없다.
TEST(SkeletalMeshClothSim_EnvironmentShapes) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    REQUIRE(!ClothEnvAddSphere(rig, ClothEnvSphereCenter).IsNull());
    REQUIRE(!ClothEnvAddBox(rig, ClothEnvBoxCenter, ClothEnvBoxExtent).IsNull());
    REQUIRE(!ClothEnvAddShape<CapsuleComponent>(
                 rig, ClothEnvCapsuleCenter, CollisionChannel::WorldStatic,
                 [](CapsuleComponent& capsule) noexcept {
                     return capsule.SetCapsuleSize(ClothEnvCapsuleRadius, ClothEnvCapsuleHalfHeight)
                         .IsOk();
                 })
                 .IsNull());
    REQUIRE(!ClothEnvAddSphere(rig, Vec3d::Zero(), CollisionChannel::WorldDynamic).IsNull());
    REQUIRE(!ClothEnvAddSphere(rig, ClothEnvFarCenter).IsNull());
    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    rig.Frames(ClothSimFirstResultFrames);

    const ClothEnvCounts counts = ClothEnvCount(rig, mesh);
    CHECK(counts.spheres == 3 && counts.boxes == 1 && counts.connections == 1);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        REQUIRE(external != nullptr);
        CHECK(ClothEnvFindSphere(*external, ClothEnvSphereCenter, ClothEnvSphereRadius) >= 0);
        const int32 top = ClothEnvFindSphere(
            *external, ClothEnvCapsuleCenter + Vec3d(0.0, 0.0, ClothEnvCapsuleHalfSegment),
            ClothEnvCapsuleRadius);
        const int32 bottom = ClothEnvFindSphere(
            *external, ClothEnvCapsuleCenter - Vec3d(0.0, 0.0, ClothEnvCapsuleHalfSegment),
            ClothEnvCapsuleRadius);
        REQUIRE(top >= 0 && bottom >= 0 && external->connections.Size() == 1);
        CHECK(external->connections[0].sphere0 == top &&
              external->connections[0].sphere1 == bottom);
        REQUIRE(external->boxes.Size() == 1);
        const ClothCollisionBox& box = external->boxes[0];
        const double thickness = static_cast<double>(ClothEnvironmentDefaultThickness);
        CHECK(box.bone == -1 && box.localPosition.Equals(ClothEnvBoxCenter, ClothEnvTolerance));
        CHECK(box.halfExtents.Equals(ClothEnvBoxExtent + Vec3d(thickness, thickness, thickness),
                                     ClothEnvTolerance));
    }));
}

// collideWithEnvironment 거짓이면 모으지 않는다. 원천 몫 뒤에 환경 몫이다(UE
// UpdateClothTransformImp 차례). environment_thickness는 상자 반폭에, environment_max_shapes 0은
// 형상 있는 body를 막는다 (설정은 다음 모으기부터 — forceCollisionUpdate로 매 프레임 모은다).
TEST(SkeletalMeshClothSim_EnvironmentSettingsAndOrder) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle body = rig.AddMesh(0);
    REQUIRE(!mesh.IsNull() && !body.IsNull());
    REQUIRE(!ClothEnvAddBox(rig, ClothEnvBoxCenter, ClothEnvBoxExtent).IsNull());
    REQUIRE(!ClothEnvAddCapsule(rig).IsNull());
    auto asset = ClothSimSourceAsset(rig.assets, rig.fixture.allocator, "root", Vec3d::Zero(),
                                     ClothSimSourceRadius);
    REQUIRE(asset);
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AddClothCollisionSource(body, asset));
        c.SetForceCollisionUpdate(true);
    }));
    rig.Frames(ClothSimFirstResultFrames);
    ClothEnvCounts counts = ClothEnvCount(rig, mesh);
    CHECK(counts.spheres == 1 && counts.boxes == 0 && counts.connections == 0);

    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    REQUIRE(rig.settings.Assign(ClothEnvThicknessName, "0.5"));
    rig.Frames(1);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        REQUIRE(external != nullptr);
        // 원천 구 뒤에 환경 캡슐 구 둘이고, 캡슐 연결 번호는 앞선 원천 구 수만큼 밀린다.
        REQUIRE(external->spheres.Size() == 3 && external->boxes.Size() == 1);
        CHECK(external->spheres[0].radius == ClothSimSourceRadius &&
              external->spheres[1].radius == ClothEnvCapsuleRadius &&
              external->spheres[2].radius == ClothEnvCapsuleRadius);
        REQUIRE(external->connections.Size() == 1);
        CHECK(external->connections[0].sphere0 == 1 && external->connections[0].sphere1 == 2);
        const double thickness = static_cast<double>(ClothEnvThickness);
        CHECK(external->boxes[0].halfExtents.Equals(
            ClothEnvBoxExtent + Vec3d(thickness, thickness, thickness), ClothEnvTolerance));
    }));

    REQUIRE(rig.settings.Assign(ClothEnvMaxShapesName, "0"));
    rig.Frames(1);
    counts = ClothEnvCount(rig, mesh);
    CHECK(counts.spheres == 1 && counts.boxes == 0 && counts.connections == 0);
}

// 끝에서 끝: 자유 정점 아래 정적 상자가 늘어지는 천을 받친다(환경 없음보다 위에 머문다).
TEST(SkeletalMeshClothSim_EnvironmentHoldsCloth) {
    Vec3 free;
    REQUIRE(ClothEnvHangOver(false, free));
    Vec3 held;
    REQUIRE(ClothEnvHangOver(true, held));
    CHECK(held.z > free.z + ClothSimFar);
}

// --- CX7c2b1 weld 환경 충돌(13.4.8절) ---

namespace {

// weld 뿌리·자식 상자 반폭이다.
const Vec3d ClothEnvWeldRootExtent(3.0, 3.0, 3.0);
const Vec3d ClothEnvWeldChildExtent(2.0, 2.0, 2.0);
// 질의 상자(천 bounds z ≥ 0 + padding 2) 안에 윗면이 들어오는 뿌리·자식 중심과 질의 상자 밖(아래
// 100 cm)의 뿌리 중심이다.
const Vec3d ClothEnvWeldRootCenter(-4.0, -4.0, -2.0);
const Vec3d ClothEnvWeldChildCenter(4.0, 4.0, -2.0);
const Vec3d ClothEnvWeldFarRootCenter(-4.0, -4.0, -100.0);
// 천 기준 자세(z = 0) 둘레의 얇은 질의 상자다(뿌리·자식 윗면과 겹친다).
const Vec3d ClothEnvWeldProbeExtent(10.0, 10.0, 1.0);

// 한 Actor에 weld 뿌리 상자(rootCenter, 시뮬레이션·중력 끔, object type rootType)와 autoWeld 자식
// 상자(childCenter, WorldStatic)를 만든다. 응답은 모두 Ignore다(접촉이 없다 — object type 질의는
// 응답을 보지 않는다). 자식이 뿌리에 weld되지 않았으면 거짓이다.
bool ClothEnvAddWeld(ClothSimRig& rig, const Vec3d& rootCenter, const Vec3d& childCenter,
                     CollisionChannel rootType, ObjectHandle& root, ObjectHandle& child) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    if (!actor) {
        return false;
    }

    auto rootComponent = world.AddComponent<BoxComponent>(actor.Value());
    auto childComponent = world.AddComponent<BoxComponent>(actor.Value());
    if (!rootComponent || !childComponent) {
        return false;
    }

    root = rootComponent.Value();
    child = childComponent.Value();
    bool configured = false;
    (void)world.With<BoxComponent>(root, [&](BoxComponent& box) noexcept {
        configured = box.SetBoxExtent(ClothEnvWeldRootExtent).IsOk() &&
                     box.SetCollisionObjectType(rootType).IsOk() &&
                     box.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk() &&
                     box.SetRelativeLocation(rootCenter).IsOk();
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
    });
    (void)world.With<BoxComponent>(child, [&](BoxComponent& box) noexcept {
        configured = configured && box.SetBoxExtent(ClothEnvWeldChildExtent).IsOk() &&
                     box.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
                     box.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk() &&
                     box.SetRelativeLocation(childCenter - rootCenter).IsOk();
        box.SetAutoWeld(true);
        configured = configured && box.AttachTo(root).IsOk();
    });
    if (!configured || !world.FinishSpawning(actor.Value()).IsOk()) {
        return false;
    }

    bool welded = false;
    (void)world.With<PrimitiveComponent>(child, [&](PrimitiveComponent& primitive) noexcept {
        welded = primitive.WeldRoot() == root;
    });
    return welded;
}

// 뿌리·자식 weld를 만든 천에서 첫 결과까지 돈 뒤 외부 목록 수다(maxShapes가 비어 있지 않으면 그
// 설정으로).
bool ClothEnvWeldCounts(const Vec3d& rootCenter, CollisionChannel rootType, StringView maxShapes,
                        ClothEnvCounts& counts) noexcept {
    ClothSimRig rig;
    if (!rig.ready) {
        return false;
    }

    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    ObjectHandle root;
    ObjectHandle child;
    if (mesh.IsNull() ||
        !ClothEnvAddWeld(rig, rootCenter, ClothEnvWeldChildCenter, rootType, root, child) ||
        (!maxShapes.IsEmpty() && !rig.settings.Assign(ClothEnvMaxShapesName, maxShapes))) {
        return false;
    }

    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    rig.Frames(ClothSimFirstResultFrames);
    counts = ClothEnvCount(rig, mesh);
    return true;
}

} // namespace

// weld body는 뿌리 원소 뒤 weld 자식 원소를 한 번 붙인다(뿌리·자식이 둘 다 질의 결과로 나와도 —
// CXD44). 값은 부분마다 자기 컴포넌트 transform이다.
TEST(SkeletalMeshClothSim_EnvironmentWeld) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    ObjectHandle root;
    ObjectHandle child;
    REQUIRE(ClothEnvAddWeld(rig, ClothEnvWeldRootCenter, ClothEnvWeldChildCenter,
                            CollisionChannel::WorldStatic, root, child));
    // 뿌리와 자식이 따로 결과로 나온다(같은 weld body).
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    REQUIRE(OverlapAll(
        *rig.fixture.world, Vec3d::Zero(), Quatd::Identity(),
        CollisionShape::Box(ClothEnvWeldProbeExtent),
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)),
        QueryParams{}, overlaps));
    bool rootFound = false;
    bool childFound = false;
    for (const OverlapResult& overlap : overlaps) {
        rootFound = rootFound || overlap.component == root;
        childFound = childFound || overlap.component == child;
    }

    REQUIRE(rootFound && childFound);
    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        REQUIRE(external != nullptr);
        REQUIRE(external->boxes.Size() == 2);
        CHECK(external->spheres.IsEmpty() && external->connections.IsEmpty());
        const double thickness = static_cast<double>(ClothEnvironmentDefaultThickness);
        const Vec3d padding(thickness, thickness, thickness);
        CHECK(external->boxes[0].localPosition.Equals(ClothEnvWeldRootCenter, ClothEnvTolerance));
        CHECK(external->boxes[0].halfExtents.Equals(ClothEnvWeldRootExtent + padding,
                                                    ClothEnvTolerance));
        CHECK(external->boxes[1].localPosition.Equals(ClothEnvWeldChildCenter, ClothEnvTolerance));
        CHECK(external->boxes[1].halfExtents.Equals(ClothEnvWeldChildExtent + padding,
                                                    ClothEnvTolerance));
    }));
}

// 자식만 질의 상자에 겹쳐도 뿌리 원소까지 붙는다(UE weld 뿌리 actor 형상 전체). 뿌리가
// WorldDynamic이면 WorldStatic 자식 결과도 쓰지 않는다(UE 뿌리 object type). 형상 수는 부분 합이라
// environment_max_shapes 1이면 붙지 않고 2면 붙는다.
TEST(SkeletalMeshClothSim_EnvironmentWeldRootRules) {
    ClothEnvCounts counts;
    REQUIRE(
        ClothEnvWeldCounts(ClothEnvWeldFarRootCenter, CollisionChannel::WorldStatic, {}, counts));
    CHECK(counts.spheres == 0 && counts.boxes == 2);
    REQUIRE(ClothEnvWeldCounts(ClothEnvWeldRootCenter, CollisionChannel::WorldDynamic, {}, counts));
    CHECK(counts.spheres == 0 && counts.boxes == 0);
    REQUIRE(ClothEnvWeldCounts(ClothEnvWeldRootCenter, CollisionChannel::WorldStatic, "1", counts));
    CHECK(counts.spheres == 0 && counts.boxes == 0);
    REQUIRE(ClothEnvWeldCounts(ClothEnvWeldRootCenter, CollisionChannel::WorldStatic, "2", counts));
    CHECK(counts.spheres == 0 && counts.boxes == 2);
}

// --- CX7c2b2 skeletal body 환경 충돌(13.4.9절) ---

namespace {

// 환경 skeletal 컴포넌트 위치(cm)다. root 뼈 body(구)는 여기, arm 뼈 body(캡슐 — 축 z)는 시험
// 메시 arm 뼈 자리(컴포넌트 공간 x ClothSimArmX)다. 둘 다 질의 상자(천 bounds z ≥ 0 + padding 2)에
// 윗면이 든다(돌린 자세 포함).
const Vec3d ClothEnvSkeletalCenter(-4.0, 0.0, -3.0);
const Vec3d ClothEnvSkeletalArmOffset(ClothSimArmX, 0.0, 0.0);
constexpr float ClothEnvBoneSphereRadius = 3.0f;
constexpr float ClothEnvBoneCapsuleRadius = 2.0f;
constexpr float ClothEnvBoneCapsuleLength = 4.0f;
// 캡슐 구 중심은 뼈 ± (length / 2)다.
constexpr double ClothEnvBoneCapsuleHalfSegment = ClothEnvBoneCapsuleLength * 0.5;
// root 뼈 body에 weld하는 구 자식(뼈 옆 y 6 cm)이다.
const Vec3d ClothEnvBoneWeldOffset(0.0, 6.0, 0.0);
constexpr float ClothEnvBoneWeldRadius = 1.5f;
constexpr usize ClothEnvBoneBodies = 2;
// 외부 목록 구 수다: 뼈 구 1 + 캡슐 구 2(+ weld 구 1). 캡슐 연결은 1이다.
constexpr usize ClothEnvBoneSpheres = 3;
constexpr usize ClothEnvBoneWeldSpheres = 4;
constexpr usize ClothEnvBoneConnections = 1;
// 돌린 자세: (1, 1, 1) 축 120°는 x → y, z → x로 보낸다(arm 자리와 캡슐 축이 함께 돈다).
const Vec3d ClothEnvTurnAxis(0.5773502691896258, 0.5773502691896258, 0.5773502691896258);
constexpr double ClothEnvTurnAngle = math::TwoPi<double> / 3.0;

// root 구·arm 캡슐 body 둘의 physics asset 사본이다(장면 원소와 천 몫을 함께 채운다).
SharedPtr<const PhysicsAssetShared> ClothEnvBonePhysics(ClothSimRig& rig) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto made = SharedPtr<PhysicsAssetShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    PhysicsAssetShared& physics = *made.Value();
    const char* const bones[] = {"root", "arm"};
    for (usize index = 0; index < ClothEnvBoneBodies; ++index) {
        auto added = physics.bodies.TryEmplaceBack(allocator);
        if (!added) {
            return {};
        }

        PhysicsAssetBodyShared& body = *added.Value();
        body.boneName = rig.assets.Intern(bones[index]);
        bool filled = false;
        if (index == 0) {
            CollisionSphere sphere;
            sphere.radius = ClothEnvBoneSphereRadius;
            filled = body.elements.TryPushBack(BodyShapeElement::Sphere(ClothEnvBoneSphereRadius))
                         .IsOk() &&
                     body.clothEnvironment.geometry.spheres.TryPushBack(sphere).IsOk();
        } else {
            CollisionCapsule capsule;
            capsule.radius = ClothEnvBoneCapsuleRadius;
            capsule.length = ClothEnvBoneCapsuleLength;
            const double halfHeight = ClothEnvBoneCapsuleHalfSegment + ClothEnvBoneCapsuleRadius;
            filled =
                body.elements
                    .TryPushBack(BodyShapeElement::Capsule(ClothEnvBoneCapsuleRadius, halfHeight))
                    .IsOk() &&
                body.clothEnvironment.geometry.capsules.TryPushBack(capsule).IsOk();
        }

        if (!filled || !physics.bodyIndices.Insert(body.boneName, static_cast<int32>(index))) {
            return {};
        }
    }

    return SharedPtr<const PhysicsAssetShared>(Move(made.Value()));
}

// 천 없는 WorldStatic skeletal(응답 모두 Ignore, 시뮬레이션 안 함)을 ClothEnvSkeletalCenter에
// rotation으로 둔다. 뼈 body 둘의 handle이 physics asset 차례로 오르지 않으면 거짓이다.
bool ClothEnvAddSkeletal(ClothSimRig& rig, bool multiBodyOverlap, const Quatd& rotation,
                         ObjectHandle& mesh) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return false;
    }

    auto added = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    SharedPtr<const PhysicsAssetShared> physics = ClothEnvBonePhysics(rig);
    if (!added || !physics) {
        return false;
    }

    mesh = added.Value();
    auto shared = rig.assets.ReadWithLods(rig.fixture.allocator, ClothSimLods, 0, {}, false, 0,
                                          Move(physics));
    bool ordered = false;
    (void)world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
        SoftObjectRef<SkinnedAsset> hero(rig.fixture.allocator);
        component.SetMultiBodyOverlap(multiBodyOverlap);
        const bool configured =
            shared && hero.TryAssign(HeroAsset, {}).IsOk() &&
            component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
            component.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
            component.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk() &&
            component.SetWorldLocationAndRotation(ClothEnvSkeletalCenter, rotation).IsOk() &&
            component.SetSkinnedAsset(hero).IsOk() &&
            component.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk();
        const Span<const PhysicsBodyHandle> bodies = component.PhysicsBodies();
        ordered = configured && bodies.Size() == ClothEnvBoneBodies && !bodies[0].IsNull() &&
                  !bodies[1].IsNull() && bodies[0].index < bodies[1].index;
    });
    return ordered;
}

// mesh root 뼈 body에 WorldStatic 구 자식(응답 Ignore)을 weld한다(시뮬레이션하지 않는 뿌리에 —
// weldToKinematicParent). weld되지 않았으면 거짓이다.
bool ClothEnvWeldToBone(ClothSimRig& rig, ObjectHandle mesh) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return false;
    }

    auto added = world.AddComponent<SphereComponent>(actor.Value());
    if (!added) {
        return false;
    }

    bool welded = false;
    (void)world.With<SphereComponent>(added.Value(), [&](SphereComponent& sphere) noexcept {
        const bool configured =
            sphere.SetSphereRadius(ClothEnvBoneWeldRadius).IsOk() &&
            sphere.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
            sphere.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
            sphere.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk() &&
            sphere
                .SetWorldLocationAndRotation(ClothEnvSkeletalCenter + ClothEnvBoneWeldOffset,
                                             Quatd())
                .IsOk();
        if (configured) {
            sphere.WeldTo(mesh, "root", true);
            welded = sphere.WeldRoot() == mesh;
        }
    });
    return welded;
}

// 천을 첫 결과까지 돌린 뒤 외부 목록을 check로 살핀다.
template <class Check>
void ClothEnvInspectExternal(ClothSimRig& rig, ObjectHandle cloth, Check&& check) noexcept {
    CHECK(rig.With(cloth,
                   [](SkeletalMeshComponent& c) noexcept { c.SetCollideWithEnvironment(true); }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.With(cloth, [&](SkeletalMeshComponent& c) noexcept {
        const ClothCollisionData* external = c.GetClothExternalCollisions();
        REQUIRE(external != nullptr);
        check(*external);
    }));
}

// 겹친 뼈 body마다 붙는다(multiBodyOverlap와 상관없이 — UE FOverlapKey의 PhysicsObject, body
// handle 차례: root 구, arm 캡슐 구 둘과 연결). 값은 뼈 body 장면 자세(scale 1)다. rotation이
// 있으면 arm 자리와 캡슐 축이 함께 돈다.
void ClothEnvCheckEachBody(bool multiBodyOverlap, const Quatd& rotation) noexcept {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!cloth.IsNull());
    ObjectHandle skeletal;
    REQUIRE(ClothEnvAddSkeletal(rig, multiBodyOverlap, rotation, skeletal));
    ClothEnvInspectExternal(rig, cloth, [&](const ClothCollisionData& external) noexcept {
        REQUIRE(external.spheres.Size() == ClothEnvBoneSpheres &&
                external.connections.Size() == ClothEnvBoneConnections);
        CHECK(external.boxes.IsEmpty());
        CHECK(ClothEnvFindSphere(external, ClothEnvSkeletalCenter, ClothEnvBoneSphereRadius) == 0);
        const Vec3d arm = ClothEnvSkeletalCenter + rotation.RotateVector(ClothEnvSkeletalArmOffset);
        const Vec3d segment =
            rotation.RotateVector(Vec3d(0.0, 0.0, ClothEnvBoneCapsuleHalfSegment));
        const int32 top = ClothEnvFindSphere(external, arm + segment, ClothEnvBoneCapsuleRadius);
        const int32 bottom = ClothEnvFindSphere(external, arm - segment, ClothEnvBoneCapsuleRadius);
        REQUIRE(top > 0 && bottom > 0);
        CHECK(external.connections[0].sphere0 == top && external.connections[0].sphere1 == bottom);
    });
}

} // namespace

TEST(SkeletalMeshClothSim_EnvironmentSkeletalEachBody) {
    ClothEnvCheckEachBody(false, Quatd());
    ClothEnvCheckEachBody(true, Quatd());
}

TEST(SkeletalMeshClothSim_EnvironmentSkeletalTurned) {
    ClothEnvCheckEachBody(false, Quatd::FromUnitAxisAngle(ClothEnvTurnAxis, ClothEnvTurnAngle));
}

// 뼈 body에 weld한 형상 컴포넌트는 그 뼈 body 원소 바로 뒤에 붙는다(weld 자식 결과가 따로 나와도
// 한 번 — CXD44). 값은 자식 컴포넌트 transform이다.
TEST(SkeletalMeshClothSim_EnvironmentSkeletalWeldedChild) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!cloth.IsNull());
    ObjectHandle skeletal;
    REQUIRE(ClothEnvAddSkeletal(rig, false, Quatd(), skeletal));
    REQUIRE(ClothEnvWeldToBone(rig, skeletal));
    ClothEnvInspectExternal(rig, cloth, [](const ClothCollisionData& external) noexcept {
        REQUIRE(external.spheres.Size() == ClothEnvBoneWeldSpheres &&
                external.connections.Size() == ClothEnvBoneConnections);
        const int32 bone =
            ClothEnvFindSphere(external, ClothEnvSkeletalCenter, ClothEnvBoneSphereRadius);
        const int32 child = ClothEnvFindSphere(
            external, ClothEnvSkeletalCenter + ClothEnvBoneWeldOffset, ClothEnvBoneWeldRadius);
        REQUIRE(bone >= 0);
        CHECK(child == bone + 1);
    });
}

// --- CX7c2b3 환경 충돌: ISM 인스턴스 body(13.4.9절 ISM 갈래) ---

namespace {

constexpr AssetId ClothEnvInstancedAsset{Guid{0x434c4f5448495300ull, 1}};
// ISM 자리(cm)다. 환경 구 시험 자리라 천 질의 상자 안이다(윗면 z 0 — 상자 아래면 −2 위).
const Vec3d ClothEnvInstancedCenter = ClothEnvSphereCenter;
// 메시는 반경 2 cm 구 하나다(장면 원소와 천 몫이 같다).
constexpr float ClothEnvInstanceRadius = 2.0f;
// 인스턴스 1의 scale이다(천 구 반경이 따른다 — 2 × 1.5 = 3, float로 정확).
constexpr double ClothEnvInstanceScale = 1.5;
constexpr float ClothEnvInstanceScaledRadius = 3.0f;
// 인스턴스는 넷이다: 0은 ISM 자리, 1은 arm 자리(scale 1.5), 2는 scale 0(빈 자리 — body 없음), 3은
// padding 밖(아래 100 cm — body는 있지만 겹치지 않는다).
const Vec3d ClothEnvInstanceFarOffset(0.0, 0.0, -100.0);
constexpr int32 ClothEnvInstanceCount = 4;
// 번호 다시 매기기 시험이 끝에 더하는 인스턴스 자리(scale 1)다.
const Vec3d ClothEnvInstanceTailOffset(0.0, 6.0, 0.0);

struct ClothEnvInstancedSetup {
    CollisionChannel objectType = CollisionChannel::WorldStatic;
    Quatd rotation;
    // 컴포넌트 scale이다(인스턴스 월드 scale은 인스턴스 scale과 곱).
    double componentScale = 1.0;
    // 거짓이면 메시 로드 사본에 천 몫이 없다.
    bool clothEnvironment = true;
};

// 천 없는 ISM(응답 모두 Ignore, 시뮬레이션 안 함)을 ClothEnvInstancedCenter에 두고 인스턴스 넷을
// 더한다. body가 0·1·3에만 있지 않거나 0의 handle이 1보다 높으면(겹침 결과 차례 전제) 거짓이다.
bool ClothEnvAddInstanced(ClothSimRig& rig, const ClothEnvInstancedSetup& setup,
                          ObjectHandle& out) noexcept {
    World& world = *rig.fixture.world;
    Allocator& allocator = rig.fixture.allocator;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return false;
    }

    auto added = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
    if (!added) {
        return false;
    }

    out = added.Value();
    const double radius = static_cast<double>(ClothEnvInstanceRadius);
    StaticMeshLoadInfo info(allocator);
    info.bounds.boxExtent = Vec3d(radius, radius, radius);
    info.bounds.sphereRadius = radius;
    if (!info.collisionElements.TryPushBack(BodyShapeElement::Sphere(radius))) {
        return false;
    }

    if (setup.clothEnvironment) {
        auto environment = SharedPtr<ClothEnvironmentGeometry>::TryMake(allocator, allocator);
        CollisionSphere sphere;
        sphere.radius = ClothEnvInstanceRadius;
        if (!environment || !environment.Value()->geometry.spheres.TryPushBack(sphere)) {
            return false;
        }

        info.clothEnvironment =
            SharedPtr<const ClothEnvironmentGeometry>(Move(environment.Value()));
    }

    const double scale = setup.componentScale;
    const Vec3d scaled(ClothEnvInstanceScale, ClothEnvInstanceScale, ClothEnvInstanceScale);
    const Transform instances[ClothEnvInstanceCount] = {
        Transform(Quatd(), Vec3d::Zero(), Vec3d::One()),
        Transform(Quatd(), ClothEnvSkeletalArmOffset, scaled),
        Transform(Quatd(), Vec3d::Zero(), Vec3d::Zero()),
        Transform(Quatd(), ClothEnvInstanceFarOffset, Vec3d::One()),
    };
    bool configured = false;
    (void)world.With<InstancedStaticMeshComponent>(out, [&](InstancedStaticMeshComponent&
                                                                instanced) noexcept {
        SoftObjectRef<StaticMesh> mesh(allocator);
        configured =
            mesh.TryAssign(ClothEnvInstancedAsset, {}).IsOk() &&
            instanced.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
            instanced.SetCollisionObjectType(setup.objectType).IsOk() &&
            instanced.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk() &&
            instanced.SetRelativeScale(Vec3d(scale, scale, scale)).IsOk() &&
            instanced.SetWorldLocationAndRotation(ClothEnvInstancedCenter, setup.rotation).IsOk() &&
            instanced.SetStaticMesh(mesh).IsOk() &&
            instanced.ApplyLoadedMeshInfo(ClothEnvInstancedAsset, info).IsOk();
        for (const Transform& instance : instances) {
            configured = configured && instanced.AddInstance(instance).IsOk();
        }

        const PhysicsBodyHandle first = instanced.GetInstanceBodyHandle(0);
        const PhysicsBodyHandle second = instanced.GetInstanceBodyHandle(1);
        configured = configured && !first.IsNull() && !second.IsNull() &&
                     first.index < second.index && instanced.GetInstanceBodyHandle(2).IsNull() &&
                     !instanced.GetInstanceBodyHandle(3).IsNull();
    });
    return configured;
}

// 겹친 인스턴스 body마다 body handle 차례로 붙는다(빈 자리·padding 밖은 없음). 값은 인스턴스
// 월드 자리이고 반경은 인스턴스 월드 scale(컴포넌트 × 인스턴스)을 따른다. rotation이 있으면
// 인스턴스 자리가 함께 돈다.
void ClothEnvCheckInstances(const Quatd& rotation, double componentScale) noexcept {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!cloth.IsNull());
    ClothEnvInstancedSetup setup;
    setup.rotation = rotation;
    setup.componentScale = componentScale;
    ObjectHandle instanced;
    REQUIRE(ClothEnvAddInstanced(rig, setup, instanced));
    const float scale = static_cast<float>(componentScale);
    ClothEnvInspectExternal(rig, cloth, [&](const ClothCollisionData& external) noexcept {
        REQUIRE(external.spheres.Size() == 2);
        CHECK(external.boxes.IsEmpty() && external.connections.IsEmpty());
        CHECK(ClothEnvFindSphere(external, ClothEnvInstancedCenter,
                                 ClothEnvInstanceRadius * scale) == 0);
        const Vec3d arm = ClothEnvInstancedCenter +
                          rotation.RotateVector(ClothEnvSkeletalArmOffset * componentScale);
        CHECK(ClothEnvFindSphere(external, arm, ClothEnvInstanceScaledRadius * scale) == 1);
    });
}

// 인스턴스 0을 지운 뒤 모아도 장면 번호와 ISM 칸이 맞는다(PhysicsModule 13.3절 3 — RemoveAtSwap은
// 끝 인스턴스를 0으로 옮기고 SetBodyIndex로 고친다, RemoveAt은 모두 당긴다). 끝에 더한 인스턴스와
// arm 인스턴스가 자기 자리·반경으로 붙고 지운 인스턴스는 없다.
void ClothEnvCheckRenumbered(bool removeAtSwap) noexcept {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!cloth.IsNull());
    ObjectHandle instanced;
    REQUIRE(ClothEnvAddInstanced(rig, ClothEnvInstancedSetup{}, instanced));
    CHECK(rig.fixture.world->With<InstancedStaticMeshComponent>(
        instanced, [&](InstancedStaticMeshComponent& component) noexcept {
            component.SetSupportRemoveAtSwap(removeAtSwap);
            const Result<int32> tail =
                component.AddInstance(Transform(Quatd(), ClothEnvInstanceTailOffset, Vec3d::One()));
            REQUIRE(tail && tail.Value() == ClothEnvInstanceCount);
            REQUIRE(component.RemoveInstance(0));
            // RemoveAtSwap이면 끝 인스턴스가 0에, 아니면 arm 인스턴스가 0에 온다.
            CHECK(!component.GetInstanceBodyHandle(0).IsNull());
        }));
    ClothEnvInspectExternal(rig, cloth, [](const ClothCollisionData& external) noexcept {
        REQUIRE(external.spheres.Size() == 2);
        CHECK(ClothEnvFindSphere(external, ClothEnvInstancedCenter, ClothEnvInstanceRadius) < 0);
        CHECK(ClothEnvFindSphere(external, ClothEnvInstancedCenter + ClothEnvInstanceTailOffset,
                                 ClothEnvInstanceRadius) >= 0);
        CHECK(ClothEnvFindSphere(external, ClothEnvInstancedCenter + ClothEnvSkeletalArmOffset,
                                 ClothEnvInstanceScaledRadius) >= 0);
    });
}

// setup의 ISM에서 아무것도 붙지 않는다.
void ClothEnvCheckInstancesSkipped(const ClothEnvInstancedSetup& setup) noexcept {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!cloth.IsNull());
    ObjectHandle instanced;
    REQUIRE(ClothEnvAddInstanced(rig, setup, instanced));
    ClothEnvInspectExternal(rig, cloth, [](const ClothCollisionData& external) noexcept {
        CHECK(external.spheres.IsEmpty() && external.boxes.IsEmpty());
    });
}

} // namespace

TEST(SkeletalMeshClothSim_EnvironmentInstancedEachBody) {
    ClothEnvCheckInstances(Quatd(), 1.0);
}

TEST(SkeletalMeshClothSim_EnvironmentInstancedTurned) {
    ClothEnvCheckInstances(Quatd::FromUnitAxisAngle(ClothEnvTurnAxis, ClothEnvTurnAngle), 1.0);
}

TEST(SkeletalMeshClothSim_EnvironmentInstancedComponentScale) {
    ClothEnvCheckInstances(Quatd(), 0.5);
}

TEST(SkeletalMeshClothSim_EnvironmentInstancedRenumbered) {
    ClothEnvCheckRenumbered(true);
    ClothEnvCheckRenumbered(false);
}

// 메시 로드 사본에 천 몫이 없으면 인스턴스 body가 겹쳐도 붙지 않는다(지원하지 않는 종류).
// WorldDynamic ISM은 질의 object type 밖이다(질의 거르기 — 인스턴스 갈래 앞).
TEST(SkeletalMeshClothSim_EnvironmentInstancedSkipped) {
    ClothEnvInstancedSetup noEnvironment;
    noEnvironment.clothEnvironment = false;
    ClothEnvCheckInstancesSkipped(noEnvironment);
    ClothEnvInstancedSetup dynamic;
    dynamic.objectType = CollisionChannel::WorldDynamic;
    ClothEnvCheckInstancesSkipped(dynamic);
}

// --- CX7d leader pose·렌더 값(13.5절) ---

namespace {

// 렌더 값 시험의 섞기 무게(leader·follower가 다르다)와 leader scale이다.
constexpr float ClothLeadLeaderBlend = 0.75f;
constexpr float ClothLeadFollowerBlend = 0.25f;
const Vec3d ClothLeadScale(2.0, 2.0, 2.0);
// 기준 본 Warning 시험의 프레임 수다(첫 결과 뒤 두 번 되돌린다).
constexpr int ClothLeadWarningFrames = ClothSimFirstResultFrames + 2;
// 메시 없는 leader를 따르는 follower의 프레임 수다(첫 결과 자리 뒤 한 번 더 되돌린다).
constexpr int ClothLeadBareFrames = ClothSimFirstResultFrames + 1;
constexpr StringView ClothLeadCategory = "WorldIntegration.SkeletalMeshCloth";
constexpr StringView ClothLeadWarningText = "as bone transforms are invalid";

// Manual 모드 로그에서 기준 본 Warning을 센다.
class ClothLeadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == ClothLeadCategory &&
            StringView(event.message)
                .Contains(ClothLeadWarningText, StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct ClothLeadLogs {
    ClothLeadLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(warnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Pumped() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    ClothLeadWarnings warnings;
    LogSystem logs;
};

// follower를 leader pose에 잇는다(leader가 null이면 끊는다).
bool ClothLeadFollow(ClothSimRig& rig, ObjectHandle follower, ObjectHandle leader) noexcept {
    bool set = false;
    CHECK(rig.With(follower, [&](SkeletalMeshComponent& c) noexcept {
        set = c.SetLeaderPoseComponent(leader).IsOk();
    }));
    return set;
}

// 묶기를 부르고 묶였는지 돌려준다.
bool ClothLeadBind(ClothSimRig& rig, ObjectHandle follower) noexcept {
    bool bound = false;
    CHECK(rig.With(follower, [&](SkeletalMeshComponent& c) noexcept {
        c.BindClothToLeaderPoseComponent();
        bound = c.IsClothBoundToLeaderComponent();
    }));
    return bound;
}

bool ClothLeadDisabled(ClothSimRig& rig, ObjectHandle mesh) noexcept {
    bool disabled = false;
    CHECK(rig.With(
        mesh, [&](SkeletalMeshComponent& c) noexcept { disabled = c.DisablesClothSimulation(); }));
    return disabled;
}

bool ClothLeadUpdate(ClothSimRig& rig, ObjectHandle mesh, ClothSimulationUpdate& update) noexcept {
    bool filled = false;
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        filled = c.GetUpdateClothSimulationData(update).IsOk();
    }));
    return filled;
}

// 지금 천 0번 결과 위치를 out에 복사한다(기다림 칸을 켠다 — 결과가 없으면 out이 빈다).
bool ClothLeadPositions(ClothSimRig& rig, ObjectHandle mesh, Array<Vec3>& out) noexcept {
    bool copied = false;
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.SetWaitForParallelClothTask(true);
        const Span<const ClothSimResult> data = c.GetCurrentClothingData();
        out.Clear();
        copied = !data.IsEmpty() && out.TryAppend(data[0].positions.View()).IsOk();
    }));
    return copied;
}

bool ClothLeadSame(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

// 묶기는 leader가 SkeletalMeshComponent이고 메시가 같고 둘 다 천 인스턴스일 때만이다(진행을 끈다).
// 풀기는 진행을 다시 켠다. leader를 뗀 뒤 풀기는 아무것도 하지 않는다(13.5.1절).
TEST(SkeletalMeshClothSim_LeaderBind) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!leader.IsNull() && !follower.IsNull());

    // leader 없음.
    CHECK(!ClothLeadBind(rig, follower));
    REQUIRE(ClothLeadFollow(rig, follower, leader));

    // leader 인스턴스 없음(allow 끔).
    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(false);
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
    }));
    CHECK(!ClothLeadBind(rig, follower));
    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(true);
        CHECK(c.RecreateClothingActors());
        CHECK(c.HasClothingSimulation());
    }));

    // 다른 메시.
    REQUIRE(rig.Apply(follower, ClothSimAllLods, ClothSimLods, VillainAsset));
    REQUIRE(rig.HasSimulation(follower));
    CHECK(!ClothLeadBind(rig, follower));
    CHECK(!ClothLeadDisabled(rig, follower));

    // 같은 메시·둘 다 인스턴스.
    REQUIRE(rig.Apply(follower, ClothSimAllLods));
    CHECK(ClothLeadBind(rig, follower));
    CHECK(ClothLeadDisabled(rig, follower));
    CHECK(!ClothLeadDisabled(rig, leader));

    CHECK(rig.With(follower, [](SkeletalMeshComponent& c) noexcept {
        c.UnbindClothFromLeaderPoseComponent();
        CHECK(!c.IsClothBoundToLeaderComponent());
        CHECK(!c.DisablesClothSimulation());
    }));

    // leader를 떼면 묶음은 남고 풀기는 아무것도 하지 않는다.
    CHECK(ClothLeadBind(rig, follower));
    REQUIRE(ClothLeadFollow(rig, follower, ObjectHandle{}));
    CHECK(rig.With(follower, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.IsClothBoundToLeaderComponent());
        c.UnbindClothFromLeaderPoseComponent(false);
        CHECK(c.IsClothBoundToLeaderComponent());
        CHECK(c.DisablesClothSimulation());
    }));
}

// 렌더 값(13.5.4절): 묶지 않은 컴포넌트는 자기 결과·섞기 무게·컴포넌트 transform(scale 포함),
// 진행을 끈 컴포넌트는 빈 결과·0, 묶은 follower는 leader 결과(자기 결과가 비어 있어도)·자기 섞기
// 무게, 묶은 뒤 leader를 떼면 빈 결과·0, 결과가 없으면 0이다.
TEST(SkeletalMeshClothSim_LeaderRenderValues) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle other = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!leader.IsNull() && !follower.IsNull() && !other.IsNull());
    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetRelativeScale(ClothLeadScale));
        CHECK(c.SetClothBlendWeight(ClothLeadLeaderBlend));
    }));
    CHECK(rig.With(follower, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetClothBlendWeight(ClothLeadFollowerBlend));
    }));
    REQUIRE(ClothLeadFollow(rig, follower, leader));
    REQUIRE(ClothLeadBind(rig, follower));

    // 첫 진행 전에는 결과가 없다.
    ClothSimulationUpdate update(rig.fixture.allocator);
    REQUIRE(ClothLeadUpdate(rig, leader, update));
    CHECK(update.results.IsEmpty());
    CHECK(update.blendWeight == 0.0f);
    CHECK(update.componentToWorld.scale == ClothLeadScale);
    REQUIRE(ClothLeadUpdate(rig, follower, update));
    CHECK(update.results.IsEmpty());
    CHECK(update.blendWeight == 0.0f);

    rig.Frames(ClothSimFirstResultFrames);
    Array<Vec3> leaderPositions(rig.fixture.allocator);
    REQUIRE(ClothLeadPositions(rig, leader, leaderPositions));
    REQUIRE(!leaderPositions.IsEmpty());
    REQUIRE(ClothLeadUpdate(rig, leader, update));
    REQUIRE(update.results.Size() == 1);
    CHECK(ClothLeadSame(update.results[0].positions.View(), leaderPositions.View()));
    CHECK(update.blendWeight == ClothLeadLeaderBlend);
    CHECK(update.componentToWorld.scale == ClothLeadScale);

    // 묶은 follower: 자기 결과는 비어 있고 렌더 값은 leader 결과다.
    Array<Vec3> followerPositions(rig.fixture.allocator);
    CHECK(ClothLeadPositions(rig, follower, followerPositions));
    CHECK(followerPositions.IsEmpty());
    REQUIRE(ClothLeadUpdate(rig, follower, update));
    REQUIRE(update.results.Size() == 1);
    CHECK(ClothLeadSame(update.results[0].positions.View(), leaderPositions.View()));
    CHECK(update.blendWeight == ClothLeadFollowerBlend);
    CHECK(update.componentToWorld.scale == Vec3d::One());

    // 진행을 끈 컴포넌트는 결과가 남아 있어도 빈다.
    Array<Vec3> otherPositions(rig.fixture.allocator);
    REQUIRE(ClothLeadPositions(rig, other, otherPositions));
    REQUIRE(!otherPositions.IsEmpty());
    CHECK(rig.With(other,
                   [](SkeletalMeshComponent& c) noexcept { c.SetDisableClothSimulation(true); }));
    REQUIRE(ClothLeadUpdate(rig, other, update));
    CHECK(update.results.IsEmpty());
    CHECK(update.blendWeight == 0.0f);

    // 묶은 뒤 leader를 떼면 빈다. 진행을 다시 켜 자기 결과가 생겨도 묶여 있으면 빈다(3 갈래는
    // 묶임이 거짓일 때만).
    REQUIRE(ClothLeadFollow(rig, follower, ObjectHandle{}));
    REQUIRE(ClothLeadUpdate(rig, follower, update));
    CHECK(update.results.IsEmpty());
    CHECK(update.blendWeight == 0.0f);
    CHECK(rig.With(follower, [](SkeletalMeshComponent& c) noexcept {
        c.SetDisableClothSimulation(false);
        CHECK(c.IsClothBoundToLeaderComponent());
    }));
    rig.Frames(ClothSimFirstResultFrames);
    REQUIRE(ClothLeadPositions(rig, follower, followerPositions));
    REQUIRE(!followerPositions.IsEmpty());
    REQUIRE(ClothLeadUpdate(rig, follower, update));
    CHECK(update.results.IsEmpty());
    CHECK(update.blendWeight == 0.0f);
}

// 렌더 값은 천 인스턴스가 있을 때만 있다(13.5.4절 — UE GetCurrentClothingData_AnyThread). 천을
// 지우거나 천 없는 메시로 바꾸면 옛 결과가 나가지 않고, 묶인 follower도 leader를 따라 빈다. 천이
// 돌아오면 결과도 돌아온다.
TEST(SkeletalMeshClothSim_RenderValuesNeedAnInstance) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    REQUIRE(ClothLeadFollow(rig, follower, leader));
    REQUIRE(ClothLeadBind(rig, follower));

    ClothSimulationUpdate update(rig.fixture.allocator);
    const auto hasResults = [&](ObjectHandle mesh) noexcept {
        CHECK(ClothLeadUpdate(rig, mesh, update));
        return !update.results.IsEmpty();
    };
    const auto isBlank = [&](ObjectHandle mesh) noexcept {
        return !hasResults(mesh) && update.blendWeight == 0.0f && update.revision == 0 &&
               !update.teleported && update.source.IsNull();
    };
    rig.Frames(ClothSimFirstResultFrames);
    REQUIRE(hasResults(leader));
    REQUIRE(hasResults(follower));

    // 천을 지운다.
    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(false);
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
    }));
    CHECK(isBlank(leader));
    CHECK(isBlank(follower));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(isBlank(leader));

    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(true);
        CHECK(c.RecreateClothingActors());
    }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(hasResults(leader));
    CHECK(hasResults(follower));

    // 천 없는 메시로 바꾼다(메시 편집기에서 천을 지우거나 만들기를 실행 취소한 경우다).
    REQUIRE(rig.Apply(leader, 0));
    REQUIRE(!rig.HasSimulation(leader));
    CHECK(isBlank(leader));
    CHECK(isBlank(follower));
    REQUIRE(rig.Apply(leader, ClothSimAllLods));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(hasResults(leader));
}

// 렌더 갱신 revision(14.3절 CX8c): 결과가 없으면 0·false, 되돌림마다 오르고, teleport 진행의
// 결과만 teleported다(그다음 되돌림은 아님). 묶인 follower는 leader의 값을 받는다.
TEST(SkeletalMeshClothSim_RenderRevision) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    REQUIRE(ClothLeadFollow(rig, follower, leader));
    REQUIRE(ClothLeadBind(rig, follower));

    ClothSimulationUpdate update(rig.fixture.allocator);
    REQUIRE(ClothLeadUpdate(rig, leader, update));
    CHECK(update.results.IsEmpty() && update.revision == 0 && !update.teleported);

    rig.Frames(ClothSimFirstResultFrames);
    REQUIRE(ClothLeadUpdate(rig, leader, update));
    REQUIRE(!update.results.IsEmpty());
    const uint64 first = update.revision;
    CHECK(first != 0 && !update.teleported);

    // 다음 되돌림까지 한 프레임씩 진행한다(worker 갈래는 합류 프레임이 늦을 수 있다).
    const auto nextRevision = [&](uint64 after) noexcept {
        for (int frame = 0; frame < ClothSimFirstResultFrames + 1; ++frame) {
            rig.Frames(1);
            if (ClothLeadUpdate(rig, leader, update) && update.revision != after) {
                return true;
            }
        }

        return false;
    };
    REQUIRE(nextRevision(first));
    const uint64 second = update.revision;
    CHECK(second > first && !update.teleported);

    CHECK(rig.With(leader,
                   [](SkeletalMeshComponent& c) noexcept { c.ForceClothNextUpdateTeleport(); }));
    REQUIRE(nextRevision(second));
    const uint64 teleportRevision = update.revision;
    CHECK(update.teleported);

    // 묶인 follower는 leader의 revision·teleported다.
    ClothSimulationUpdate followerUpdate(rig.fixture.allocator);
    REQUIRE(ClothLeadUpdate(rig, follower, followerUpdate));
    REQUIRE(!followerUpdate.results.IsEmpty());
    CHECK(followerUpdate.revision == teleportRevision && followerUpdate.teleported);

    REQUIRE(nextRevision(teleportRevision));
    CHECK(update.revision > teleportRevision && !update.teleported);

    // 천을 다시 만들면 그 자리 되돌림이 이어지지 않는 결과다. 결과가 비면(첫 진행 전) 출처·
    // revision이 없다 — 렌더러가 천을 껐다가 다음 결과를 처음 받는 자료(이전 = 현재)로 둔다.
    CHECK(rig.With(leader,
                   [](SkeletalMeshComponent& c) noexcept { CHECK(c.RecreateClothingActors()); }));
    REQUIRE(ClothLeadUpdate(rig, leader, update));
    if (update.results.IsEmpty()) {
        CHECK(update.revision == 0 && update.source.IsNull() && !update.teleported);
    } else {
        CHECK(update.teleported && update.source == leader);
    }

    // 진행을 멈춘 동안의 되돌림(결과 공간만 맞춤)은 대기 teleport가 있어도 이어진다.
    REQUIRE(nextRevision(update.revision));
    CHECK(rig.With(leader, [](SkeletalMeshComponent& c) noexcept {
        c.SuspendClothingSimulation();
        c.ForceClothNextUpdateTeleport();
    }));
    REQUIRE(nextRevision(update.revision));
    CHECK(!update.teleported);
    REQUIRE(ClothLeadUpdate(rig, follower, followerUpdate));
    CHECK(followerUpdate.source == leader);
}

// 묶은 follower의 기다림은 leader의 진행 중 작업까지 합류한다(13.5.3절 — worker 갈래). 기다림
// 꺼짐이면 LateUpdate의 leader 결과는 앞 프레임 것이고 follower 기다림 뒤 그 자리에서 바뀐다.
TEST(SkeletalMeshClothSim_LeaderJoin) {
    SystemAllocator schedulerAllocator;
    WorkerScheduler scheduler(schedulerAllocator);
    REQUIRE(scheduler.Start(ClothSimSchedulerConfig(ClothSimInFlight)));
    {
        ClothSimRig rig(true, &scheduler);
        REQUIRE(rig.ready);
        ClothSimProbe probe;
        probe.mesh = rig.AddMesh(ClothSimAllLods);
        ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
        REQUIRE(!probe.mesh.IsNull() && !follower.IsNull());
        REQUIRE(ClothLeadFollow(rig, follower, probe.mesh));
        REQUIRE(ClothLeadBind(rig, follower));
        probe.context = &follower;
        REQUIRE(rig.AddObserver(probe));
        rig.Frames(ClothSimFirstResultFrames);

        probe.late = [](World& world, ClothSimProbe& p) noexcept {
            ++p.calls;
            Vec3 before;
            Vec3 after;
            bool beforeFound = false;
            bool afterFound = false;
            const ObjectHandle bound = *static_cast<const ObjectHandle*>(p.context);
            CHECK(world.With<SkeletalMeshComponent>(p.mesh, [&](SkeletalMeshComponent& c) noexcept {
                beforeFound = ClothSimPeek(c, ClothSimFreeVertex, before);
            }));
            CHECK(world.With<SkeletalMeshComponent>(bound, [](SkeletalMeshComponent& c) noexcept {
                c.WaitForExistingParallelClothSimulation();
            }));
            CHECK(world.With<SkeletalMeshComponent>(p.mesh, [&](SkeletalMeshComponent& c) noexcept {
                afterFound = ClothSimPeek(c, ClothSimFreeVertex, after);
            }));
            p.found = beforeFound && afterFound && !(after == before);
            p.late = nullptr;
        };
        rig.Frames(1);
        CHECK(probe.calls == 1);
        CHECK(probe.found);
    }

    CHECK(scheduler.Shutdown());
}

// 되돌림(13.5.2절): leader 메시가 없으면 결과를 모두 비운다. leader 메시에 천 기준 본이 없으면(다른
// 이름 pool — 본 표가 모두 −1) 결과가 비고 Warning은 인스턴스마다 한 번이다.
TEST(SkeletalMeshClothSim_LeaderWriteback) {
    ClothLeadLogs logs;
    LogInstallScope installed(logs.logs);
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle bare = rig.AddBareMesh();
    const ObjectHandle follower = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!bare.IsNull() && !follower.IsNull());
    REQUIRE(ClothLeadFollow(rig, follower, bare));
    rig.Frames(ClothLeadBareFrames);
    // 천이 모든 LOD에 있으니 follower LOD가 메시 LOD 안이면 진행한다(빈 결과는 되돌림 때문이다).
    CHECK(rig.With(follower, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() >= 0);
        CHECK(c.PredictedLod() < static_cast<int32>(ClothSimLods));
    }));
    Array<Vec3> positions(rig.fixture.allocator);
    CHECK(ClothLeadPositions(rig, follower, positions));
    CHECK(positions.IsEmpty());
    CHECK(logs.Pumped() == 0);

    // 대조: leader를 떼면 같은 follower가 다시 결과를 낸다.
    REQUIRE(ClothLeadFollow(rig, follower, ObjectHandle{}));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(ClothLeadPositions(rig, follower, positions));
    CHECK(!positions.IsEmpty());

    {
        SkinnedAssets foreign(rig.fixture);
        REQUIRE(foreign.ready);
        const ObjectHandle leader = rig.AddBareMesh();
        REQUIRE(!leader.IsNull());
        REQUIRE(rig.ApplyShared(leader, VillainAsset,
                                foreign.ReadWithLods(rig.fixture.allocator, ClothSimLods)));
        REQUIRE(ClothLeadFollow(rig, follower, leader));
        rig.Frames(ClothLeadWarningFrames);
        CHECK(ClothLeadPositions(rig, follower, positions));
        CHECK(positions.IsEmpty());
        CHECK(logs.Pumped() == 1);
        // foreign 이름 pool을 쥔 메시 사본을 그 pool보다 먼저 놓는다.
        rig.fixture.world.Reset();
    }
}

#if ROCKS_WITH_EDITOR_DATA
// 천을 만들 때 읽는 값의 편집은 천을 다시 만든다(EngineRuntime 38.15절). 실행 중 setter는 다음
// 만들기 때 쓰인다.
TEST(ClothSimulation_EditRecreatesTheCloth) {
    using namespace component_edit_test_support;
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(1);
    REQUIRE(!mesh.IsNull());
    World& world = *rig.fixture.world;
    ComponentEditTarget target{&world, &rig.fixture.types, &rig.fixture.allocator, mesh,
                               GeneratedType<SkeletalMeshComponent>::Id()};
    const auto simulates = [&]() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.HasClothingSimulation(); });
    };
    REQUIRE(simulates());
    REQUIRE(target.Edit("allowClothActors", false));
    CHECK(simulates());
    world.FlushDeferredEditEffects();
    CHECK(!simulates());
    REQUIRE(target.Edit("allowClothActors", true));
    world.FlushDeferredEditEffects();
    CHECK(simulates());

    REQUIRE(
        rig.With(mesh, [](SkeletalMeshComponent& c) noexcept { c.SetAllowClothActors(false); }));
    REQUIRE(target.Edit("overrideMinLod", true));
    world.FlushDeferredEditEffects();
    CHECK(simulates());
}
#endif

} // namespace rocks::test::skeletal_mesh_cloth_simulation_tests_file
