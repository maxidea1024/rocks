#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectAccessContext.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <TestSupport/Test.h>
#include <World/Actor.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/LightBake/LightBakePortal.generated.h>
#include <World/LightBake/LightBakePortal.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

#include "../Private/EnginePlumeVariables.h"
#include "../Private/StaticMeshPortMeshData.h"
#include "../Private/StaticMeshPortNames.h"
#include "../Private/StaticMeshPortTransforms.h"
#include "EnginePlumeStaticMeshWorld.h"

// PU8g3b StaticMesh 포트 World 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "World(찾기·tick)", 9.20.4·9.20.5절). 쿠킹 메시를
// 로드하는 World에서 실행 객체를 효과 인스턴스에 붙여 찾기 차례(모드 다섯 × 차례 1–5), 로드 대기,
// tick의 다시 만들기 판단, ISM·변환, LOD 고르기와 CVar, 메시 검사를 본다. 컴포넌트 API 셋과 쿠킹
// 의존은 PlumeCook/Tests/PlumeStaticMeshCookTests.cpp가 본다.
namespace engine_plume_static_mesh_find_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_static_mesh_world_test;
using Mode = PlumeStaticMeshSourceMode;
using plume_compiler_test::PlumeCompilerTestLogs;

constexpr StringView NoMeshInfo = "StaticMesh port has no valid mesh - {System}";
constexpr StringView NoManagerWarning =
    "Plume port StaticMeshPort of system {System} has no world asset manager - the mesh is not "
    "read";
constexpr StringView LoadWarning =
    "Plume port StaticMeshPort of system {System} could not load mesh {Mesh} ({Error})";
constexpr StringView PolyteWarning =
    "Plume StaticMeshPort mesh has no fallback render LODs. Enable the Polyte fallback mesh to fix "
    "this issue. System: {System}, Mesh: {Mesh}";
constexpr StringView CpuInfo = "StaticMesh port used by CPU emitter and does not allow CPU access. "
                               "System: {System}, Mesh: {Mesh}";
constexpr StringView UserSourceName = "User.Source";
constexpr StringView UserLodName = "User.Lod";

// 찾은 결과가 (component, mesh)인가다(mesh 0은 메시 없음).
bool Found(MeshPortInstance& port, ObjectHandle component, uint64 mesh) noexcept {
    StaticMeshPortInstanceData& state = port.State();
    return port.live && state.sourceComponent == component &&
           state.meshAsset == (mesh == 0 ? AssetId{} : MeshId(mesh));
}

ObjectHandle LevelOf(StaticMeshWorldRig& rig, ObjectHandle actor) noexcept {
    auto level =
        rig.world->With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
    return level ? level.Value() : ObjectHandle{};
}

ObjectHandle OwnerOf(StaticMeshWorldRig& rig, ObjectHandle component) noexcept {
    auto owner = rig.world->With<Component>(
        component, [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

// referrer(효과 자리 컴포넌트)의 Level에서 actor를 가리키는 원천 Actor 칸이다.
void PointAt(StaticMeshWorldRig& rig, StaticMeshPortSettings& settings, ObjectHandle actor,
             ObjectHandle referrer) noexcept {
    auto ref = rig.world->MakeEntityRef(rig.allocator, actor, LevelOf(rig, OwnerOf(rig, referrer)));
    plume_hand_test::Need(ref && settings.sourceActor.Assign(ref.Value()).IsOk(),
                          "source actor was not set");
}

// owner에 자식 Actor 컴포넌트를 더해 type의 Actor를 자식으로 만든다. 부모와 같은 클래스는 자식이 될
// 수 없다.
ObjectHandle AddChildActor(StaticMeshWorldRig& rig, ObjectHandle owner, TypeId type) noexcept {
    auto mount = rig.world->AddComponent<ChildActorComponent>(owner);
    if (!mount || !rig.world->With<ChildActorComponent>(
                      mount.Value(), [type](ChildActorComponent& value) noexcept {
                          return value.SetChildActorClass(ClassRef<Actor>(type));
                      })) {
        return {};
    }

    return rig.world->ChildActorOf(mount.Value());
}

// 원천 컴포넌트(차례 1): 모드 Default·Source는 그 컴포넌트와 메시(LOD 0 — 정점 12), 다른 모드는
// 보지 않는다. 정적 메시가 아닌 컴포넌트는 건너뛰고 뒤 차례(기본 메시)로 간다.
TEST(EnginePlumeStaticMeshFind_SourceComponent) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(actor, MeshThreeLods);
    const ObjectHandle scene = rig.AddSceneComponent(actor);
    REQUIRE((!mesh.IsNull() && !scene.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    for (const Mode mode : {Mode::Default, Mode::Source}) {
        StaticMeshPortSettings settings = MeshSettings(rig, mode, MeshOneQuad);
        settings.sourceComponent = mesh;
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(Found(port, mesh, MeshThreeLods));
        CHECK(port.MeshValid());
        CHECK(port.VertexCount() == ThreeLodVertices(0));
        CHECK(port.State().componentValid);
    }

    for (const Mode mode : {Mode::AttachParent, Mode::MeshParameterBinding}) {
        StaticMeshPortSettings settings = MeshSettings(rig, mode);
        settings.sourceComponent = mesh;
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(Found(port, ObjectHandle{}, 0));
        CHECK(!port.MeshValid());
    }

    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default, MeshOneQuad);
    settings.sourceComponent = scene;
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(Found(port, ObjectHandle{}, MeshOneQuad));
}

// 원천 Actor(차례 2): StaticMeshActor root는 메시가 비어도 그것, 그 밖 Actor는 메시가 있는 첫 정적
// 메시 컴포넌트다. Actor가 풀리면 User 값·붙은 부모(3)를 보지 않고 기본 메시(4)로 간다.
TEST(EnginePlumeStaticMeshFind_SourceActor) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    auto meshActor = rig.world->SpawnActor<StaticMeshActor>();
    REQUIRE(meshActor);
    auto root =
        rig.world->With<StaticMeshActor>(meshActor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    REQUIRE((root && !root.Value().IsNull()));
    const ObjectHandle plain = rig.SpawnActor();
    const ObjectHandle empty = rig.AddMeshComponent(plain, 0);
    const ObjectHandle filled = rig.AddMeshComponent(plain, MeshOneQuad);
    const ObjectHandle bare = rig.SpawnActor();
    (void)rig.AddSceneComponent(bare);
    // 효과 자리는 메시 컴포넌트 아래다(붙은 부모 차례가 찾을 수 있는 자리).
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle parent = rig.AddMeshComponent(holder, MeshThreeLods);
    const ObjectHandle anchor = rig.AddSceneComponent(holder, parent);
    REQUIRE((!empty.IsNull() && !filled.IsNull() && !anchor.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);

    struct Case {
        ObjectHandle actor;
        ObjectHandle component;
        uint64 mesh;
    };
    const Case cases[] = {{meshActor.Value(), root.Value(), 0},
                          {plain, filled, MeshOneQuad},
                          {bare, ObjectHandle{}, MeshMinLod1}};
    for (const Case& item : cases) {
        StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default, MeshMinLod1);
        PointAt(rig, settings, item.actor, anchor);
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(Found(port, item.component, item.mesh));
    }

    // Source 모드는 기본 메시를 보지 않는다.
    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Source, MeshMinLod1);
    PointAt(rig, settings, bare, anchor);
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(Found(port, ObjectHandle{}, 0));
}

// User 값(차례 3a): 정적 메시 컴포넌트(메시가 빈 것 포함)·Actor(그 안에서 찾기)·그 밖 객체(없음 →
// 붙은 부모를 봄). 모드 MeshParameterBinding은 붙은 부모를 보지 않는다.
TEST(EnginePlumeStaticMeshFind_UserValue) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle empty = rig.AddMeshComponent(actor, 0);
    const ObjectHandle owned = rig.SpawnActor();
    const ObjectHandle inside = rig.AddMeshComponent(owned, MeshOneQuad);
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle parent = rig.AddMeshComponent(holder, MeshThreeLods);
    const ObjectHandle anchor = rig.AddSceneComponent(holder, parent);
    const ObjectHandle other = rig.AddSceneComponent(actor);
    REQUIRE((!empty.IsNull() && !inside.IsNull() && !anchor.IsNull() && !other.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().AddParameter(UserSourceName, PlumeTypes::Object));

    struct Case {
        ObjectHandle value;
        Mode mode;
        ObjectHandle component;
        uint64 mesh;
    };
    const Case cases[] = {
        {empty, Mode::MeshParameterBinding, empty, 0},
        {owned, Mode::Default, inside, MeshOneQuad},
        {other, Mode::Default, parent, MeshThreeLods},
        {other, Mode::MeshParameterBinding, ObjectHandle{}, 0},
    };
    for (const Case& item : cases) {
        REQUIRE(instance->Users().SetObject(UserSourceName, item.value, PlumeObjectSpace::World));
        StaticMeshPortSettings settings = MeshSettings(rig, item.mode);
        REQUIRE(settings.meshParameter.TryAssign(UserSourceName));
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(Found(port, item.component, item.mesh));
    }
}

// User 값이 메시 에셋 객체(Asset 공간)면 그 에셋이다. World tick처럼 World 문맥이 열린 동안에도
// 찾는다(에셋 Registry의 Package 읽기가 WrongContext이던 결함 — 2027-01-01).
TEST(EnginePlumeStaticMeshFind_UserMeshAssetInWorldScope) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    REQUIRE(!rig.AddMeshComponent(actor, MeshOneQuad).IsNull());
    REQUIRE(rig.SettleAndTick());
    auto lease = rig.manager->AcquireResidentLease(MeshId(MeshOneQuad));
    REQUIRE(lease);
    ObjectHandle mesh;
    REQUIRE(rig.manager->With(
        lease.Value(), [&](ObjectHandle representative) noexcept { mesh = representative; }));
    REQUIRE(!mesh.IsNull());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().AddParameter(UserSourceName, PlumeTypes::Object));
    REQUIRE(instance->Users().SetObject(UserSourceName, mesh, PlumeObjectSpace::Asset));

    const ObjectAccessScope scope(rig.world->Access());
    StaticMeshPortSettings settings = MeshSettings(rig, Mode::MeshParameterBinding);
    REQUIRE(settings.meshParameter.TryAssign(UserSourceName));
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(Found(port, ObjectHandle{}, MeshOneQuad));
}

// 붙은 부모(차례 3b): 자기 포함 사슬에서 첫 정적 메시 컴포넌트(메시가 비어도 — 중간 비메시
// 컴포넌트는 건너뜀), 사슬에 없으면 붙은 뿌리 Actor(사슬 맨 위 컴포넌트의 Actor — 효과 컴포넌트의
// Actor가 아님)에서 찾는다. 모드 Default에서 메시가 빈 컴포넌트를 찾으면 기본 메시(4)를 보지
// 않는다.
TEST(EnginePlumeStaticMeshFind_AttachParent) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle chainActor = rig.SpawnActor();
    const ObjectHandle top = rig.AddMeshComponent(chainActor, 0);
    const ObjectHandle middle = rig.AddSceneComponent(chainActor, top);
    const ObjectHandle anchor = rig.AddSceneComponent(chainActor, middle);
    // 사슬에 메시 컴포넌트가 없고 뿌리 Actor가 메시를 가진다. 효과 컴포넌트는 다른 Actor의 것이고
    // 그 Actor에도 (사슬 밖) 메시 컴포넌트가 있다(효과 Actor에서 찾으면 그것이 나옴).
    const ObjectHandle rootActor = rig.SpawnActor();
    const ObjectHandle rootScene = rig.AddSceneComponent(rootActor);
    const ObjectHandle rootMesh = rig.AddMeshComponent(rootActor, MeshOneQuad);
    const ObjectHandle effectActor = rig.SpawnActor();
    const ObjectHandle decoy = rig.AddMeshComponent(effectActor, MeshThreeLods);
    const ObjectHandle lone = rig.AddSceneComponent(effectActor, rootScene);
    REQUIRE((!anchor.IsNull() && !lone.IsNull() && !rootMesh.IsNull() && !decoy.IsNull()));
    REQUIRE(rig.SettleAndTick());

    PlumeSystemInstance* chained = rig.AddEffect(anchor);
    PlumeSystemInstance* rooted = rig.AddEffect(lone);
    REQUIRE((chained != nullptr && rooted != nullptr));
    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::AttachParent, MeshOneQuad),
                              chained);
        CHECK(Found(port, top, 0));
    }

    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad),
                              chained);
        CHECK(Found(port, top, 0));
    }

    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default), rooted);
        CHECK(Found(port, rootMesh, MeshOneQuad));
    }

    // 모드 DefaultMeshOnly는 붙은 부모를 보지 않는다.
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::DefaultMeshOnly, MeshOneQuad),
                          chained);
    CHECK(Found(port, ObjectHandle{}, MeshOneQuad));
}

// 자식 Actor에 메시가 없으면 부모 Actor에서 찾는다. User 값과 붙은 부모가 그렇다(UE
// ResolveStaticMesh의 bRecurseParents).
TEST(EnginePlumeStaticMeshFind_ChildActorAsksItsParent) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle top = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(top, MeshOneQuad);
    const ObjectHandle middle = AddChildActor(rig, top, ObjectTypeIdOf<LightBakePortal>());
    const ObjectHandle child =
        AddChildActor(rig, middle, ObjectTypeIdOf<LightBakeImportanceVolume>());
    // 붙이지 않은 컴포넌트라 부착이 아니라 부모 Actor로 올라가야 메시에 닿는다.
    REQUIRE((!mesh.IsNull() && !child.IsNull()));
    const ObjectHandle anchor = rig.AddSceneComponent(child);
    REQUIRE(!anchor.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::AttachParent), instance);
        CHECK(Found(port, mesh, MeshOneQuad));
    }

    REQUIRE(instance->Users().AddParameter(UserSourceName, PlumeTypes::Object));
    REQUIRE(instance->Users().SetObject(UserSourceName, child, PlumeObjectSpace::World));
    StaticMeshPortSettings settings = MeshSettings(rig, Mode::MeshParameterBinding);
    REQUIRE(settings.meshParameter.TryAssign(UserSourceName));
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(Found(port, mesh, MeshOneQuad));
}

// 미리보기 메시(차례 5)는 편집 World에서만 쓴다(게임 World는 아님).
TEST(EnginePlumeStaticMeshFind_PreviewMesh) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        StaticMeshWorldRig rig(kind);
        REQUIRE(rig.ready);
        PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
        REQUIRE(instance != nullptr);
        StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default);
        REQUIRE(settings.previewMesh.TryAssign(MeshId(MeshOneQuad), {}));
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(Found(port, ObjectHandle{}, kind == WorldKind::Editor ? MeshOneQuad : 0));
    }
}

// 상주하지 않은 기본 메시: 로드 대기 동안 메시 없음·경고 없음, 상주한 뒤 tick이 다시 만들기를
// 요청하고 다시 만든 인스턴스는 메시가 있다. 매니페스트에 없는 메시는 Warning 한 번이다. 메시가
// 없으면 Info 한 줄이다.
TEST(EnginePlumeStaticMeshFind_DefaultMeshLoad) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance);
    REQUIRE(port.live);
    CHECK(Found(port, ObjectHandle{}, MeshOneQuad));
    CHECK(!port.MeshValid());
    CHECK(!port.Tick());
    REQUIRE(rig.Settle());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.MeshValid());
    CHECK(port.VertexCount() == static_cast<int32>(QuadCorners));
    CHECK(!port.Tick());
    CHECK(logs.Count(LogLevel::Warning, LoadWarning) == 0);

    MeshPortInstance missing(rig.allocator, MeshSettings(rig, Mode::Default, MeshMissing),
                             instance);
    REQUIRE(missing.live);
    REQUIRE(rig.Settle());
    (void)missing.Tick();
    (void)missing.Tick();
    CHECK(!missing.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, LoadWarning) == 1);

    MeshPortInstance none(rig.allocator, MeshSettings(rig, Mode::Default), instance);
    CHECK(none.live);
    CHECK(logs.Count(LogLevel::Info, NoMeshInfo) == 1);
}

// 로드 중 컴포넌트 메시: (컴포넌트, 메시 없음)으로 시작하고 기본 메시를 쓰지 않는다. 로드가 끝나면
// tick이 다시 만들기를 요청하고 다시 만들면 컴포넌트 메시다.
TEST(EnginePlumeStaticMeshFind_ComponentLoading) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(actor, MeshOneQuad);
    REQUIRE(!mesh.IsNull());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default, MeshThreeLods);
    settings.sourceComponent = mesh;
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(Found(port, mesh, 0));
    CHECK(!port.MeshValid());
    REQUIRE(rig.SettleAndTick());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(Found(port, mesh, MeshOneQuad));
    CHECK(port.MeshValid());
}

// World 자산 관리자가 없으면 Warning 한 번·메시 없음·초기화 성공이다(PUD357).
TEST(EnginePlumeStaticMeshFind_NoAssetManager) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    StaticMeshWorldRig rig(WorldKind::Game, false);
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance);
    CHECK(port.live);
    CHECK(!port.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, NoManagerWarning) == 1);
}

// tick 다시 만들기 판단: 그대로면 거짓, 컴포넌트 메시 바뀜·LOD User 값 바뀜·찾기 결과 바뀜·
// 컴포넌트 지움이면 참이다.
TEST(EnginePlumeStaticMeshFind_Rebuild) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(actor, MeshThreeLods);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().AddParameter(UserLodName, PlumeTypes::Int));
    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default);
    settings.sourceComponent = mesh;
    REQUIRE(settings.lodIndexUser.TryAssign(UserLodName));
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    REQUIRE(port.MeshValid());
    CHECK(!port.Tick());
    CHECK(!port.Tick());

    // LOD User 값: 0 → 1이면 고른 LOD가 바뀐다.
    REQUIRE(instance->Users().SetInt(UserLodName, 1));
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.State().lodIndex == 1);
    CHECK(port.VertexCount() == ThreeLodVertices(1));
    CHECK(!port.Tick());

    // 컴포넌트 메시를 바꾸면(로드 뒤) 찾기 결과가 바뀐다.
    REQUIRE(rig.SetMesh(mesh, MeshOneQuad));
    REQUIRE(rig.SettleAndTick());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(Found(port, mesh, MeshOneQuad));
    CHECK(!port.Tick());

    // 컴포넌트를 지우면 참이고, 다시 만들면 원천 차례를 건너뛴다.
    REQUIRE(rig.world->DestroyComponent(mesh));
    REQUIRE(rig.Tick());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(Found(port, ObjectHandle{}, 0));
    CHECK(!port.Tick());
}

// ISM: instanceIndex −1·범위 밖은 컴포넌트 변환, 범위 안은 그 인스턴스 World 변환이다.
// SetInstanceIndex가 바꾼 번호는 captureTransformsPerFrame 켠 다음 tick에도 그 인스턴스 변환이다
// (UE는 다음 tick에 컴포넌트 변환으로 되돌아감 — PUD349).
TEST(EnginePlumeStaticMeshFind_Instanced) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    auto added = rig.world->AddComponent<InstancedStaticMeshComponent>(actor);
    REQUIRE(added);
    const ObjectHandle ism = added.Value();
    REQUIRE(rig.SetMesh(ism, MeshOneQuad));
    const Transform placed(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(rig.Place(ism, placed));
    const Transform first(Quatd::Identity(), Vec3d(0.0, 50.0, 0.0), Vec3d(1.0, 1.0, 1.0));
    const Transform second(Quatd::Identity(), Vec3d(0.0, 0.0, 70.0), Vec3d(2.0, 2.0, 2.0));
    auto instanced = rig.world->With<InstancedStaticMeshComponent>(
        ism, [&](InstancedStaticMeshComponent& value) noexcept {
            return value.AddInstance(first).IsOk() && value.AddInstance(second).IsOk();
        });
    REQUIRE((instanced && instanced.Value()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);

    const struct {
        int32 index;
        Vec3d translation;
    } cases[] = {{-1, Vec3d(100.0, 0.0, 0.0)},
                 {0, Vec3d(100.0, 50.0, 0.0)},
                 {1, Vec3d(100.0, 0.0, 70.0)},
                 {2, Vec3d(100.0, 0.0, 0.0)}};
    for (const auto& item : cases) {
        StaticMeshPortSettings settings = MeshSettings(rig, Mode::Source);
        settings.sourceComponent = ism;
        settings.instanceIndex = item.index;
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        REQUIRE(port.live);
        const Mat4& matrix = port.State().transform;
        CHECK(matrix.m[12] == static_cast<float>(item.translation.x));
        CHECK(matrix.m[13] == static_cast<float>(item.translation.y));
        CHECK(matrix.m[14] == static_cast<float>(item.translation.z));
    }

    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Source);
    settings.sourceComponent = ism;
    settings.captureTransformsPerFrame = true;
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    REQUIRE(port.live);
    CHECK(port.State().transform.m[13] == 0.0f);
    // SetInstanceIndex의 몫(번호 바꾸고 변환 다시 채움)이다.
    port.State().instanceIndex = 0;
    StaticMeshPortApplyTransforms(port.State());
    CHECK(port.State().transform.m[13] == 50.0f);
    CHECK(!port.Tick());
    CHECK(port.State().instanceIndex == 0);
    CHECK(port.State().transform.m[12] == 100.0f);
    CHECK(port.State().transform.m[13] == 50.0f);
}

// 변환: 메시 컴포넌트가 없어도 tile offset을 더하고(효과 tile (3, −1, 0) — UE 시스템 변환도 tile
// 상대라 같은 뜻), captureTransformsPerFrame이 켜지면 tick이 이전·지금을 옮기고 꺼지면 그대로다.
TEST(EnginePlumeStaticMeshFind_Transforms) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const double tile = static_cast<double>(PlumeLwcTileSize);
    const Vec3d far(3.4 * tile, -1.2 * tile, 0.0);
    PlumeSystemInstance* farInstance =
        rig.AddEffect(ObjectHandle{}, Transform(Quatd::Identity(), far, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(farInstance != nullptr);
    REQUIRE((rig.Tick() && rig.Tick()));
    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default), farInstance);
        REQUIRE(port.live);
        const Vec3d tileOrigin = Vec3d(farInstance->LwcTile()) * tile;
        CHECK(tileOrigin == Vec3d(3.0 * tile, -1.0 * tile, 0.0));
        const Vec3d local = far - tileOrigin;
        CHECK(port.State().transform.m[12] == static_cast<float>(local.x));
        CHECK(port.State().transform.m[13] == static_cast<float>(local.y));
    }

    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(actor, MeshOneQuad);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    for (const bool capture : {true, false}) {
        REQUIRE(rig.Place(mesh, Transform::Identity()));
        StaticMeshPortSettings settings = MeshSettings(rig, Mode::Source);
        settings.sourceComponent = mesh;
        settings.captureTransformsPerFrame = capture;
        MeshPortInstance port(rig.allocator, Move(settings), instance);
        REQUIRE(port.MeshValid());
        const Transform moved(Quatd::Identity(), Vec3d(5.0, 6.0, 7.0), Vec3d(1.0, 1.0, 1.0));
        REQUIRE(rig.Place(mesh, moved));
        CHECK(!port.Tick());
        const StaticMeshPortInstanceData& state = port.State();
        CHECK(state.prevTransform.m[12] == 0.0f);
        CHECK(state.transform.m[12] == (capture ? 5.0f : 0.0f));
        CHECK(state.transform.m[14] == (capture ? 7.0f : 0.0f));
    }
}

// OwnerToMeshVector: 효과와 메시가 tile (3, −1, 0)에 있어도 두 절대 위치의 차다. UE는 컴포넌트 절대
// 위치에서 tile 상대 시스템 위치를 빼 tile 원점만큼 틀린다(PUD349).
TEST(EnginePlumeStaticMeshFind_OwnerToMeshVectorTile) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    const double tile = static_cast<double>(PlumeLwcTileSize);
    const Vec3d far(3.4 * tile, -1.2 * tile, 0.0);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddMeshComponent(actor, MeshOneQuad);
    REQUIRE(!mesh.IsNull());
    const Vec3d offset(10.0, 20.0, 30.0);
    REQUIRE(rig.Place(mesh, Transform(Quatd::Identity(), far + offset, Vec3d(1.0, 1.0, 1.0))));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance =
        rig.AddEffect(ObjectHandle{}, Transform(Quatd::Identity(), far, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(instance != nullptr);
    REQUIRE((rig.Tick() && rig.Tick()));

    StaticMeshPortSettings settings = MeshSettings(rig, Mode::Source);
    settings.sourceComponent = mesh;
    MeshPortInstance port(rig.allocator, Move(settings), instance);
    REQUIRE(port.MeshValid());
    const Vec3d tileOrigin = Vec3d(instance->LwcTile()) * tile;
    REQUIRE(tileOrigin.x != 0.0);
    const Vec3 vector = port.State().ownerToMeshVector;
    CHECK(vector.x == 10.0f);
    CHECK(vector.y == 20.0f);
    CHECK(vector.z == 30.0f);
    // UE 식: 컴포넌트 절대 위치 − (시스템 절대 위치 − tile 원점) = offset + tile 원점.
    CHECK(vector.x != static_cast<float>(offset.x + tileOrigin.x));
}

// LOD: 음수 요청(N + r), 범위 밖 요청은 N − 1, 최소 LOD 아래는 최소 LOD. CVar 1은 m = max(최소 LOD,
// N − I)라 최소 LOD를 지킨다(UE 대입은 0 — PUD349).
TEST(EnginePlumeStaticMeshFind_Lod) {
    StaticMeshVariables variables;
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    const struct {
        uint64 mesh;
        int32 request;
        int32 lod;
    } cases[] = {{MeshThreeLods, -1, 2}, {MeshThreeLods, 1, 1}, {MeshThreeLods, 9, 2},
                 {MeshMinLod1, 0, 1},    {MeshMinLod1, -3, 1},  {MeshMinLod1, 2, 2}};
    for (const char* line :
         {"plume.static_mesh.use_inline_lods_only 0", "plume.static_mesh.use_inline_lods_only 1",
          "plume.static_mesh.use_inline_lods_only 2"}) {
        REQUIRE(variables.Run(line));
        for (const auto& item : cases) {
            StaticMeshPortSettings settings = MeshSettings(rig, Mode::Default, item.mesh);
            settings.lodIndex = item.request;
            MeshPortInstance port(rig.allocator, Move(settings), instance);
            REQUIRE(rig.Settle());
            if (port.Tick()) {
                port.Rebuild();
            }

            CHECK(port.MeshValid());
            CHECK(port.State().lodIndex == item.lod);
            CHECK(port.VertexCount() == ThreeLodVertices(item.lod));
            CHECK(port.State().minLod == (item.mesh == MeshMinLod1 ? 1 : 0));
        }
    }
}

// LOD 고르기 세부(StaticMeshPortSelectLod 직접): 하한이 정점 없는 LOD를 건너뛴다(FirstValidLod).
// 하한 뒤에 정점 있는 LOD가 없으면(lo = −1) 범위 밖 요청은 메시 없음(−1), 범위 안 요청은 그대로다
// (UE 같음). CVar 2는 allowSamplingFromStreamingLods 참·거짓이 지금(I = N) 같은 값이다.
TEST(EnginePlumeStaticMeshFind_LodSelect) {
    StaticMeshVariables variables;
    SystemAllocator allocator;
    StaticMesh skipped(allocator);
    StaticMesh tail(allocator);
    for (const uint32 vertices : {0u, 8u, 4u}) {
        auto lod = skipped.renderData.lods.TryEmplaceBack(skipped.renderData.lods.GetAllocator());
        REQUIRE(lod);
        lod.Value()->vertexCount = vertices;
    }

    for (const uint32 vertices : {4u, 0u, 0u}) {
        auto lod = tail.renderData.lods.TryEmplaceBack(tail.renderData.lods.GetAllocator());
        REQUIRE(lod);
        lod.Value()->vertexCount = vertices;
    }

    tail.minLod.defaultValue = 1;
    int32 minLod = -1;
    CHECK(StaticMeshPortSelectLod(skipped, 0, false, minLod) == 1);
    CHECK(minLod == 0);
    CHECK(StaticMeshPortSelectLod(skipped, 2, false, minLod) == 2);
    CHECK(StaticMeshPortSelectLod(tail, -4, false, minLod) == -1);
    CHECK(minLod == 1);
    CHECK(StaticMeshPortSelectLod(tail, 2, false, minLod) == 2);

    REQUIRE(variables.Run("plume.static_mesh.use_inline_lods_only 2"));
    for (const bool streaming : {false, true}) {
        CHECK(StaticMeshPortSelectLod(skipped, -3, streaming, minLod) == 1);
        CHECK(StaticMeshPortSelectLod(tail, -1, streaming, minLod) == 2);
        CHECK(minLod == 1);
    }
}

// 메시 검사: 렌더 LOD 없는 Polyte 메시는 Warning·메시 없음. 정점 byte가 없는 LOD는 CPU 함수를
// 결합한 시스템이면 Info·메시 없음, 아니면 메시 유효(정점 창 없음 — 수 0, 소켓 값은 있음).
TEST(EnginePlumeStaticMeshFind_MeshChecks) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    auto loaded = [&](MeshPortInstance& port) noexcept {
        REQUIRE(rig.Settle());
        if (port.Tick()) {
            port.Rebuild();
        }
    };

    MeshPortInstance polyte(rig.allocator, MeshSettings(rig, Mode::Default, MeshPolyteOnly),
                            instance);
    loaded(polyte);
    CHECK(!polyte.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, PolyteWarning) == 1);

    MeshPortInstance plain(rig.allocator, MeshSettings(rig, Mode::Default, MeshNoVertices),
                           instance);
    loaded(plain);
    CHECK(plain.MeshValid());
    CHECK(plain.VertexCount() == 0);
    REQUIRE(plain.State().sockets.Size() == 1);
    CHECK(plain.State().sockets[0].location.x == static_cast<float>(NoVerticesSocketX));

    PlumeCompiledSystemData compiled;
    auto port = compiled.systemUpdate.ports.TryEmplaceBack(rig.allocator);
    auto external = compiled.systemUpdate.externals.TryEmplaceBack(rig.allocator);
    REQUIRE((port && external));
    external.Value()->port = 0;
    REQUIRE(external.Value()->function.TryAssign(static_mesh_port::GetVertexCount));
    MeshPortInstance cpu(rig.allocator, MeshSettings(rig, Mode::Default, MeshNoVertices), instance,
                         &compiled);
    loaded(cpu);
    CHECK(!cpu.MeshValid());
    CHECK(logs.Count(LogLevel::Info, CpuInfo) == 1);
}

// plume.static_mesh.fail_data_interface가 참이면 초기화가 실패한다(Unsupported).
TEST(EnginePlumeStaticMeshFind_FailVariable) {
    StaticMeshVariables variables;
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    REQUIRE(variables.Run("plume.static_mesh.fail_data_interface true"));
    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default), instance);
        CHECK(!port.live);
        CHECK(port.initError == ErrorCode::Unsupported);
    }

    REQUIRE(variables.Run("plume.static_mesh.fail_data_interface false"));
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default), instance);
    CHECK(port.live);
}

} // namespace engine_plume_static_mesh_find_tests_file
