#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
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
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>

#include "EnginePlumeSkeletalMeshWorld.h"

// PU8g4b SkeletalMesh 포트 World 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "World", 9.21.4·9.21.5절). 쿠킹 스킨 메시를
// 로드하는 World에서 실행 객체를 효과 인스턴스에 붙여 찾기 차례 1–7(User 값·원천 컴포넌트·원천
// Actor·붙은 부모·직접 자식·기본 메시·미리보기 메시), 클래스·태그 검사, 로드 대기, LOD·영역 고르기,
// 메시 검사, tick의 다시 만들기 판단, 변환을 본다. 공유 skinning은
// EnginePlumeSkeletalMeshSkinningTests.cpp, 컴포넌트 API 넷과 쿠킹 의존은
// PlumeCook/Tests/PlumeSkeletalMeshCookTests.cpp가 본다.
namespace engine_plume_skeletal_mesh_find_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using Mode = PlumeSkeletalMeshSourceMode;
using plume_compiler_test::PlumeCompilerTestLogs;

constexpr StringView NoMeshInfo = "SkeletalMesh port has no valid mesh - {System}";
constexpr StringView WaitingInfo =
    "Plume port SkeletalMeshPort of system {System} is waiting for component #{Component} to load "
    "its mesh";
constexpr StringView NoLodsInfo =
    "Plume port SkeletalMeshPort of system {System} has no valid LODs on mesh {Mesh}";
constexpr StringView LoadWarning =
    "Plume port SkeletalMeshPort of system {System} could not load mesh {Mesh} ({Error})";
constexpr StringView MissingRegionWarning =
    "Plume port SkeletalMeshPort of system {System} is trying to use region {Region} on mesh "
    "{Mesh}, which does not provide this region";
constexpr StringView DifferentLodWarning =
    "Plume port SkeletalMeshPort of system {System} uses regions on different LODs of mesh {Mesh}";
constexpr StringView EmptyRegionWarning =
    "Plume port SkeletalMeshPort of system {System} uses region {Region} with no triangles on "
    "mesh {Mesh}";
constexpr StringView BonesWarning =
    "Plume port SkeletalMeshPort of system {System} could not build the bone list of mesh {Mesh} "
    "({Error})";
constexpr StringView ReadWarning =
    "Plume port SkeletalMeshPort of system {System} could not read mesh {Mesh} LOD {Lod} ({Error})";
constexpr StringView UserTypeWarning =
    "Plume port SkeletalMeshPort of system {System} user parameter {Parameter} holds {Type}, which "
    "is neither an actor nor a skeletal mesh component";
constexpr StringView UserSourceName = "User.Body";

ObjectHandle LevelOf(SkeletalMeshWorldRig& rig, ObjectHandle actor) noexcept {
    auto level =
        rig.world->With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
    return level ? level.Value() : ObjectHandle{};
}

ObjectHandle OwnerOf(SkeletalMeshWorldRig& rig, ObjectHandle component) noexcept {
    auto owner = rig.world->With<Component>(
        component, [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

ObjectHandle RootOf(SkeletalMeshWorldRig& rig, ObjectHandle actor) noexcept {
    auto root =
        rig.world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// referrer(효과 자리 컴포넌트)의 Level에서 actor를 가리키는 원천 Actor 칸이다.
void PointAt(SkeletalMeshWorldRig& rig, SkeletalMeshPortSettings& settings, ObjectHandle actor,
             ObjectHandle referrer) noexcept {
    auto ref = rig.world->MakeEntityRef(rig.allocator, actor, LevelOf(rig, OwnerOf(rig, referrer)));
    plume_hand_test::Need(ref && settings.sourceActor.Assign(ref.Value()).IsOk(),
                          "source actor was not set");
}

// owner에 자식 Actor 컴포넌트를 더해 type의 Actor를 자식으로 만든다. 부모와 같은 클래스는 자식이 될
// 수 없다.
ObjectHandle AddChildActor(SkeletalMeshWorldRig& rig, ObjectHandle owner, TypeId type) noexcept {
    auto mount = rig.world->AddComponent<ChildActorComponent>(owner);
    if (!mount || !rig.world->With<ChildActorComponent>(
                      mount.Value(), [type](ChildActorComponent& value) noexcept {
                          return value.SetChildActorClass(ClassRef<Actor>(type));
                      })) {
        return {};
    }

    return rig.world->ChildActorOf(mount.Value());
}

// 원천 컴포넌트(차례 2): 모드 Default·Source는 그 컴포넌트(클래스·태그 검사 없음 — Poseable도)와
// 메시(마지막 LOD — 정점 4), 뼈 목록은 컴포넌트 사본 것(뼈 다섯 + 가상 뼈)이다. 다른 모드는 보지
// 않는다.
TEST(EnginePlumeSkeletalMeshFind_SourceComponent) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle poseable = rig.AddPoseable(actor, MeshBody);
    REQUIRE(!poseable.IsNull());
    REQUIRE(rig.SettleAndTick());
    REQUIRE(rig.Loaded(poseable));
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    for (const Mode mode : {Mode::Default, Mode::Source}) {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, mode, MeshSmall);
        settings.anyTag = false;
        settings.sourceComponent = poseable;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(poseable, MeshBody));
        CHECK(port.MeshValid());
        CHECK(port.State().componentValid);
        CHECK(port.State().lodIndex == BodyLodCount - 1);
        CHECK(port.VertexCount() == static_cast<int32>(BodyLod1Vertices));
        REQUIRE(port.State().bones);
        CHECK(port.State().bones->BoneCount() == static_cast<uint32>(SceneBoneCount));
    }

    for (const Mode mode : {Mode::AttachParent, Mode::ChildrenOnly}) {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, mode);
        settings.sourceComponent = poseable;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(ObjectHandle{}, 0));
        CHECK(!port.MeshValid());
    }
}

// 원천 Actor(차례 3): SkeletalMeshActor는 메시가 빈 컴포넌트도 그것이다. 그 밖 Actor는 root와 그
// 자손 가운데 메시가 있는 첫 컴포넌트이고, 직접 자식을 모두 본 뒤 내려간다(A, B, A1 차례에서 B).
TEST(EnginePlumeSkeletalMeshFind_SourceActor) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    auto meshActor = rig.world->SpawnActor<SkeletalMeshActor>();
    REQUIRE(meshActor);
    auto owned = rig.world->With<SkeletalMeshActor>(
        meshActor.Value(),
        [](SkeletalMeshActor& value) noexcept { return value.SkeletalMeshComponentHandle(); });
    REQUIRE((owned && !owned.Value().IsNull()));

    const ObjectHandle plain = rig.SpawnActor();
    const ObjectHandle root = rig.AddSceneComponent(plain);
    const ObjectHandle first = rig.AddSkeletal(plain, 0, root);
    const ObjectHandle second = rig.AddSkeletal(plain, MeshSmall, root);
    const ObjectHandle deep = rig.AddSkeletal(plain, MeshBody, first);
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle anchor = rig.AddSceneComponent(holder);
    REQUIRE((!second.IsNull() && !deep.IsNull() && !anchor.IsNull()));
    REQUIRE(RootOf(rig, plain) == root);
    REQUIRE(rig.SettleAndTick());

    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source, MeshBody);
        PointAt(rig, settings, meshActor.Value(), anchor);
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(owned.Value(), 0));
        CHECK(!port.State().waitingForCopy);
        CHECK(logs.Count(LogLevel::Info, NoMeshInfo) == 1);
    }

    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default);
    PointAt(rig, settings, plain, anchor);
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(port.Found(second, MeshSmall));
    CHECK(port.MeshValid());
}

// 원천 Actor가 풀리면 사슬이 거기서 끝난다(UE else-if — cpp 1715): 그 Actor에서 아무것도 찾지
// 못해도 붙은 부모를 보지 않고 기본 메시다. 원천 Actor가 없으면 붙은 부모다.
TEST(EnginePlumeSkeletalMeshFind_SourceActorEndsChain) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle empty = rig.SpawnActor();
    const ObjectHandle emptyRoot = rig.AddSceneComponent(empty);
    const ObjectHandle meshless = rig.AddSkeletal(empty, 0, emptyRoot);
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle parent = rig.AddSkeletal(holder, MeshBody);
    const ObjectHandle anchor = rig.AddSceneComponent(holder, parent);
    REQUIRE((!meshless.IsNull() && !anchor.IsNull()));
    REQUIRE(RootOf(rig, empty) == emptyRoot);
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default, MeshSmall);
        PointAt(rig, settings, empty, anchor);
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(ObjectHandle{}, MeshSmall));
    }

    SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshSmall),
                             instance);
    CHECK(port.Found(parent, MeshBody));
}

// SkeletalMeshActor의 컴포넌트가 태그에 맞지 않으면 root와 그 자손으로 이어 간다(UE
// FindActorSkelMeshComponent — 거기서 끝내지 않는다, cpp 1633–1641).
TEST(EnginePlumeSkeletalMeshFind_SkeletalMeshActorFallback) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    auto meshActor = rig.world->SpawnActor<SkeletalMeshActor>();
    REQUIRE(meshActor);
    auto owned = rig.world->With<SkeletalMeshActor>(
        meshActor.Value(),
        [](SkeletalMeshActor& value) noexcept { return value.SkeletalMeshComponentHandle(); });
    REQUIRE((owned && !owned.Value().IsNull()));
    REQUIRE(RootOf(rig, meshActor.Value()) == owned.Value());
    REQUIRE(rig.SetMesh(owned.Value(), MeshBody));
    const ObjectHandle tagged = rig.AddSkeletal(meshActor.Value(), MeshSmall, owned.Value());
    REQUIRE(!tagged.IsNull());
    REQUIRE(rig.SetTags(tagged, {"Hero"}));
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle anchor = rig.AddSceneComponent(holder);
    REQUIRE(!anchor.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
        PointAt(rig, settings, meshActor.Value(), anchor);
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(owned.Value(), MeshBody));
    }

    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
    settings.anyTag = false;
    SetTexts(settings.componentTags, {"Hero"});
    PointAt(rig, settings, meshActor.Value(), anchor);
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(port.Found(tagged, MeshSmall));
}

// User 값(차례 1): SkeletalMeshComponent면 그것(클래스·태그 검사 없음), Actor면 Actor에서 찾기,
// 다른 SkinnedMeshComponent 파생(Poseable)과 그 밖 객체는 Warning 한 번(인스턴스 데이터마다)과
// 메시 없음이다. 묶였으면 모드와 상관없이 다른 차례를 보지 않는다.
TEST(EnginePlumeSkeletalMeshFind_UserValue) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle direct = rig.AddSkeletal(actor, MeshSmall);
    const ObjectHandle owned = rig.SpawnActor();
    const ObjectHandle ownedRoot = rig.AddSceneComponent(owned);
    const ObjectHandle inside = rig.AddSkeletal(owned, MeshBody, ownedRoot);
    const ObjectHandle poseActor = rig.SpawnActor();
    const ObjectHandle poseable = rig.AddPoseable(poseActor, MeshBody);
    const ObjectHandle holder = rig.SpawnActor();
    const ObjectHandle parent = rig.AddSkeletal(holder, MeshBody);
    const ObjectHandle anchor = rig.AddSceneComponent(holder, parent);
    REQUIRE((!direct.IsNull() && !inside.IsNull() && !poseable.IsNull() && !anchor.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().AddParameter(UserSourceName, PlumeTypes::Object));

    // heroTag: 칸에 태그 Hero를 둔다(어느 컴포넌트도 갖지 않는다 — User 값의
    // SkeletalMeshComponent는 그래도 받고, Actor 찾기는 태그를 본다).
    struct Case {
        ObjectHandle value;
        Mode mode;
        bool heroTag;
        ObjectHandle component;
        uint64 mesh;
        bool warns;
    };
    const Case cases[] = {
        {direct, Mode::AttachParent, true, direct, MeshSmall, false},
        {owned, Mode::Default, false, inside, MeshBody, false},
        {owned, Mode::Default, true, ObjectHandle{}, 0, false},
        {poseable, Mode::Default, false, ObjectHandle{}, 0, true},
        {anchor, Mode::Default, false, ObjectHandle{}, 0, true},
        {ObjectHandle{}, Mode::Default, false, ObjectHandle{}, 0, false},
    };
    usize warnings = 0;
    for (const Case& item : cases) {
        REQUIRE(instance->Users().SetObject(UserSourceName, item.value, PlumeObjectSpace::World));
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, item.mode);
        REQUIRE(settings.meshParameter.TryAssign(UserSourceName));
        if (item.heroTag) {
            settings.anyTag = false;
            SetTexts(settings.componentTags, {"Hero"});
        }

        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(item.component, item.mesh));
        warnings += item.warns ? 1 : 0;
        CHECK(logs.Count(LogLevel::Warning, UserTypeWarning) == warnings);
        CHECK(!port.Tick());
        CHECK(logs.Count(LogLevel::Warning, UserTypeWarning) == warnings);
    }
}

// 클래스·태그(차례 4의 Actor 찾기): 빈 클래스는 SkeletalMeshComponent만(Poseable 건너뜀),
// PoseableMeshComponent 클래스는 Poseable, 태그 목록은 그 태그를 가진 것만, 빈 목록(anyTag)은
// 모두다.
TEST(EnginePlumeSkeletalMeshFind_ClassAndTags) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle root = rig.AddSceneComponent(actor);
    const ObjectHandle poseable = rig.AddPoseable(actor, MeshBody, root);
    const ObjectHandle skeletal = rig.AddSkeletal(actor, MeshSmall, root);
    const ObjectHandle anchor = rig.AddSceneComponent(actor, root);
    REQUIRE((!poseable.IsNull() && !skeletal.IsNull() && !anchor.IsNull()));
    REQUIRE(rig.SetTags(poseable, {"Hero"}));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);

    struct Case {
        bool poseableClass;
        bool heroTag;
        ObjectHandle component;
        uint64 mesh;
    };
    const Case cases[] = {
        {false, false, skeletal, MeshSmall},
        {true, false, poseable, MeshBody},
        {false, true, ObjectHandle{}, 0},
        {true, true, poseable, MeshBody},
    };
    for (const Case& item : cases) {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::AttachParent);
        if (item.poseableClass) {
            settings.componentClass =
                ClassRef<SkinnedMeshComponent>(TypeIdOf<PoseableMeshComponent>());
        }

        if (item.heroTag) {
            settings.anyTag = false;
            SetTexts(settings.componentTags, {"Hero"});
        }

        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(item.component, item.mesh));
    }
}

// 붙은 부모(차례 4): 자기 포함 사슬의 첫 SkeletalMeshComponent(메시가 비어도 — 기본 메시를 보지
// 않음). 모드 DefaultMeshOnly는 사슬을 보지 않고 기본 메시다.
TEST(EnginePlumeSkeletalMeshFind_AttachParent) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle top = rig.AddSkeletal(actor, 0);
    const ObjectHandle middle = rig.AddSceneComponent(actor, top);
    const ObjectHandle anchor = rig.AddSceneComponent(actor, middle);
    REQUIRE(!anchor.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(anchor);
    REQUIRE(instance != nullptr);
    for (const Mode mode : {Mode::Default, Mode::AttachParent}) {
        SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, mode, MeshSmall), instance);
        CHECK(port.Found(top, 0));
        CHECK(!port.MeshValid());
    }

    SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::DefaultMeshOnly, MeshSmall),
                             instance);
    CHECK(port.Found(ObjectHandle{}, MeshSmall));
}

// 붙은 사슬의 뿌리가 자식 Actor이고 거기에 메시가 없으면 부모 Actor에서 찾는다. User 값은
// 올라가지 않는다(UE FindActorSkelMeshComponent의 bRecurseParents).
TEST(EnginePlumeSkeletalMeshFind_ChildActorAsksItsParent) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle top = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddSkeletal(top, MeshSmall);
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
        SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::AttachParent), instance);
        CHECK(port.Found(mesh, MeshSmall));
    }

    REQUIRE(instance->Users().AddParameter(UserSourceName, PlumeTypes::Object));
    REQUIRE(instance->Users().SetObject(UserSourceName, child, PlumeObjectSpace::World));
    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::AttachParent);
    REQUIRE(settings.meshParameter.TryAssign(UserSourceName));
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(port.Found(ObjectHandle{}, 0));
}

// 직접 자식(차례 5 — ChildrenOnly만): 메시가 있는 직접 자식이고, 메시 빈 자식과 손자는 아니다.
TEST(EnginePlumeSkeletalMeshFind_Children) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle effect = rig.AddSceneComponent(actor);
    const ObjectHandle empty = rig.AddSkeletal(actor, 0, effect);
    const ObjectHandle child = rig.AddSkeletal(actor, MeshSmall, effect);
    const ObjectHandle lone = rig.AddSceneComponent(actor);
    const ObjectHandle between = rig.AddSceneComponent(actor, lone);
    const ObjectHandle grandchild = rig.AddSkeletal(actor, MeshBody, between);
    REQUIRE((!empty.IsNull() && !child.IsNull() && !grandchild.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* withChild = rig.AddEffect(effect);
    PlumeSystemInstance* withGrandchild = rig.AddEffect(lone);
    REQUIRE((withChild != nullptr && withGrandchild != nullptr));
    {
        SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::ChildrenOnly),
                                 withChild);
        CHECK(port.Found(child, MeshSmall));
    }

    SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::ChildrenOnly),
                             withGrandchild);
    CHECK(port.Found(ObjectHandle{}, 0));
}

// 미리보기 메시(차례 7)는 편집 World에서만 쓴다(모든 모드 — 게임 World는 아님).
TEST(EnginePlumeSkeletalMeshFind_PreviewMesh) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        SkeletalMeshWorldRig rig(kind);
        REQUIRE(rig.ready);
        PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
        REQUIRE(instance != nullptr);
        for (const Mode mode : {Mode::Default, Mode::ChildrenOnly}) {
            SkeletalMeshPortSettings settings = SkinnedSettings(rig, mode);
            REQUIRE(settings.previewMesh.TryAssign(SkinnedId(MeshSmall), {}));
            SkinnedPortInstance port(rig.allocator, Move(settings), instance);
            CHECK(port.Found(ObjectHandle{}, kind == WorldKind::Editor ? MeshSmall : 0));
        }
    }
}

// 기본 메시(차례 6): 로드 대기 동안 메시 없음·경고 없음, 상주한 뒤 tick이 다시 만들기를 요청하고
// 다시 만든 인스턴스는 메시가 있다(뼈 목록은 인스턴스가 만든다 — 컴포넌트 없음, 공유 skinning
// 없음). 매니페스트에 없는 메시는 Warning 한 번, 메시가 없으면 Info 한 줄이다.
TEST(EnginePlumeSkeletalMeshFind_DefaultMeshLoad) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshSmall),
                             instance);
    REQUIRE(port.live);
    CHECK(port.Found(ObjectHandle{}, MeshSmall));
    CHECK(!port.MeshValid());
    CHECK(!port.Tick());
    REQUIRE(rig.Settle());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.MeshValid());
    CHECK(!port.State().componentValid);
    CHECK(port.VertexCount() == static_cast<int32>(SkinnedQuadCorners));
    REQUIRE(port.State().bones);
    CHECK(port.State().bones->BoneCount() == static_cast<uint32>(SceneBoneCount));
    CHECK(!port.State().skinning);
    CHECK(port.State().skinningMode == PlumeSkeletalMeshSkinningMode::None);
    CHECK(!port.Tick());
    CHECK(logs.Count(LogLevel::Warning, LoadWarning) == 0);

    SkinnedPortInstance missing(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshMissing),
                                instance);
    REQUIRE(missing.live);
    REQUIRE(rig.Settle());
    (void)missing.Tick();
    (void)missing.Tick();
    CHECK(!missing.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, LoadWarning) == 1);

    SkinnedPortInstance none(rig.allocator, SkinnedSettings(rig, Mode::Default), instance);
    CHECK(none.live);
    CHECK(logs.Count(LogLevel::Info, NoMeshInfo) == 1);
}

// 메시가 빈 컴포넌트를 찾으면 기본 메시를 보지 않는다(메시 없음 Info). 메시 참조는 있고 사본이 아직
// 없으면 "메시 준비 안 됨" Info 한 번이고, 그 사이 tick은 다시 만들지 않으며, 사본이 오면 tick이
// 다시 만들기를 요청하고 다시 만든 인스턴스는 그 메시다.
TEST(EnginePlumeSkeletalMeshFind_ComponentLoading) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle empty = rig.AddSkeletal(actor, 0);
    const ObjectHandle loading = rig.AddSkeletal(actor, MeshBody);
    REQUIRE((!empty.IsNull() && !loading.IsNull()));
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default, MeshSmall);
        settings.sourceComponent = empty;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        CHECK(port.Found(empty, 0));
        CHECK(logs.Count(LogLevel::Info, NoMeshInfo) == 1);
    }

    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default, MeshSmall);
    settings.sourceComponent = loading;
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    CHECK(port.Found(loading, 0));
    CHECK(port.State().waitingForCopy);
    CHECK(!port.MeshValid());
    CHECK(logs.Count(LogLevel::Info, WaitingInfo) == 1);
    CHECK(!port.Tick());
    CHECK(!port.Tick());
    REQUIRE(rig.SettleAndTick());
    REQUIRE(rig.Loaded(loading));
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.Found(loading, MeshBody));
    CHECK(port.MeshValid());
    CHECK(!port.State().waitingForCopy);
    CHECK(!port.Tick());
    CHECK(logs.Count(LogLevel::Info, WaitingInfo) == 1);
}

// LOD(영역 없음): wholeMeshLod −1은 마지막 LOD, 범위 안은 그것, 범위 밖은 자른다. LOD 0은 면적
// 가중 표가 있고 LOD 1은 없다.
TEST(EnginePlumeSkeletalMeshFind_Lod) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddSkeletal(actor, MeshBody);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);

    struct Case {
        int32 request;
        int32 lod;
        uint32 vertices;
        bool weighted;
    };
    const Case cases[] = {
        {-1, 1, BodyLod1Vertices, false}, {0, 0, BodyLod0Vertices, true},
        {1, 1, BodyLod1Vertices, false},  {7, 1, BodyLod1Vertices, false},
        {-5, 0, BodyLod0Vertices, true},
    };
    for (const Case& item : cases) {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
        settings.sourceComponent = mesh;
        settings.wholeMeshLod = item.request;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        REQUIRE(port.MeshValid());
        CHECK(port.State().lodIndex == item.lod);
        CHECK(port.VertexCount() == static_cast<int32>(item.vertices));
        CHECK(port.State().filterMode == SkeletalMeshPortFilterMode::None);
        CHECK(port.State().areaWeighted == item.weighted);
        CHECK(!port.Tick());
    }
}

// 영역: 하나는 그 LOD·SingleRegion, 같은 LOD 여럿은 MultiRegion(모두 면적 가중이면 영역 넓이
// 비율 표), 가중 없는 영역이 끼면 가중 없음. LOD가 다른 둘·없는 영역·삼각형 없는 영역·쿠킹이 LOD를
// 찾지 못한 영역은 초기화 실패(InvalidArgument)와 각 Warning이다.
TEST(EnginePlumeSkeletalMeshFind_Regions) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddSkeletal(actor, MeshBody);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    auto settingsFor = [&](std::initializer_list<StringView> regions) noexcept {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
        settings.sourceComponent = mesh;
        // 영역이 있으면 wholeMeshLod는 쓰지 않는다.
        settings.wholeMeshLod = 1;
        SetTexts(settings.samplingRegions, regions);
        return settings;
    };

    {
        SkinnedPortInstance port(rig.allocator, settingsFor({RegionArms}), instance);
        REQUIRE(port.MeshValid());
        const SkeletalMeshPortInstanceData& state = port.State();
        CHECK(state.lodIndex == 0);
        CHECK(state.filterMode == SkeletalMeshPortFilterMode::SingleRegion);
        CHECK(state.areaWeighted);
        REQUIRE(state.samplingRegions.Size() == 1);
        CHECK(state.samplingRegions[0] == 0);
        CHECK(state.regionTable.Count() == 0);
    }

    {
        SkinnedPortInstance port(rig.allocator, settingsFor({RegionHands, RegionArms}), instance);
        REQUIRE(port.MeshValid());
        const SkeletalMeshPortInstanceData& state = port.State();
        CHECK(state.filterMode == SkeletalMeshPortFilterMode::MultiRegion);
        CHECK(state.areaWeighted);
        REQUIRE(state.samplingRegions.Size() == 2);
        CHECK(state.samplingRegions[0] == 1);
        CHECK(state.samplingRegions[1] == 0);
        CHECK(state.regionTable.Count() == 2);
        CHECK(state.regionTable.TotalWeight() == 500.0f);
    }

    {
        SkinnedPortInstance port(rig.allocator, settingsFor({RegionLegs}), instance);
        REQUIRE(port.MeshValid());
        CHECK(port.State().lodIndex == 1);
        CHECK(!port.State().areaWeighted);
    }

    struct Failure {
        StringView first;
        StringView second;
        StringView warning;
    };
    const Failure failures[] = {
        {RegionArms, RegionLegs, DifferentLodWarning},
        {"Nope", StringView(), MissingRegionWarning},
        {RegionEmpty, StringView(), EmptyRegionWarning},
        {RegionGone, StringView(), EmptyRegionWarning},
    };
    for (const Failure& item : failures) {
        const usize before = logs.Count(LogLevel::Warning, item.warning);
        SkinnedPortInstance port(rig.allocator,
                                 item.second.IsEmpty() ? settingsFor({item.first})
                                                       : settingsFor({item.first, item.second}),
                                 instance);
        CHECK(!port.live);
        CHECK(port.initError == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Warning, item.warning) == before + 1);
    }
}

// 메시 검사: 렌더 LOD 없음은 Info·메시 없음, 정점 byte가 빠진 LOD(전용 서버 쿠킹)는 메시 있음·정점
// 창 없음(뼈 함수는 값이 있다), 영역 쿠킹 삼각형 수를 고친 패키지는 정점 창 검증이 거절해
// Warning·메시 없음(초기화는 성공 — 영역 대조 전에 막힌다), 스켈레톤 없는 메시는 뼈 목록
// Warning·메시 없음이고 다음 tick이 같은 메시를 다시 검사하지 않는다(Warning 한 번).
TEST(EnginePlumeSkeletalMeshFind_MeshChecks) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    auto loaded = [&](uint64 mesh) noexcept {
        return SkinnedSettings(rig, Mode::DefaultMeshOnly, mesh);
    };

    {
        SkinnedPortInstance port(rig.allocator, loaded(MeshNoLods), instance);
        REQUIRE(rig.Settle());
        REQUIRE(port.Tick());
        port.Rebuild();
        CHECK(port.live);
        CHECK(!port.MeshValid());
        CHECK(logs.Count(LogLevel::Info, NoLodsInfo) == 1);
        CHECK(!port.Tick());
        CHECK(logs.Count(LogLevel::Info, NoLodsInfo) == 1);
    }

    {
        SkinnedPortInstance port(rig.allocator, loaded(MeshServer), instance);
        REQUIRE(rig.Settle());
        REQUIRE(port.Tick());
        port.Rebuild();
        CHECK(port.MeshValid());
        CHECK(!port.State().lod.HasValue());
        CHECK(port.State().lodIndex == 0);
        CHECK(port.State().bones);
        const PortVmResult count =
            RunPortVm(skeletal_mesh_port::Type, skeletal_mesh_port::FunctionVersion, port.runtime,
                      port.storage, skeletal_mesh_port::GetBoneCount, {});
        REQUIRE(count.ran);
        CHECK(count.Int(0, 0) == SceneBoneCount);
    }

    {
        SkeletalMeshPortSettings settings = loaded(MeshBadRegion);
        SetTexts(settings.samplingRegions, {RegionArms});
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        REQUIRE(rig.Settle());
        REQUIRE(port.Tick());
        port.Rebuild();
        CHECK(port.live);
        CHECK(!port.MeshValid());
        CHECK(logs.Count(LogLevel::Warning, ReadWarning) == 1);
        CHECK(!port.Tick());
        CHECK(logs.Count(LogLevel::Warning, ReadWarning) == 1);
    }

    SkinnedPortInstance port(rig.allocator, loaded(MeshNoSkeleton), instance);
    REQUIRE(rig.Settle());
    REQUIRE(port.Tick());
    port.Rebuild();
    CHECK(port.live);
    CHECK(!port.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, BonesWarning) == 1);
    CHECK(!port.Tick());
    CHECK(!port.Tick());
    CHECK(logs.Count(LogLevel::Warning, BonesWarning) == 1);
}

// tick 다시 만들기 판단: 그대로면 거짓, 컴포넌트 메시 바뀜·LOD 바뀜(영역 없음 — 같은 메시)·찾기
// 결과 바뀜·컴포넌트 지움이면 참이다.
TEST(EnginePlumeSkeletalMeshFind_Rebuild) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddSkeletal(actor, MeshBody);
    const ObjectHandle other = rig.AddSkeletal(actor, MeshSmall);
    REQUIRE((!mesh.IsNull() && !other.IsNull()));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default);
    settings.sourceComponent = mesh;
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    REQUIRE(port.MeshValid());
    CHECK(!port.Tick());
    REQUIRE(rig.Tick());
    CHECK(!port.Tick());

    // 컴포넌트 메시를 바꾸면(로드 뒤) 찾기 결과가 바뀐다.
    REQUIRE(rig.SetMesh(mesh, MeshSmall));
    REQUIRE(rig.SettleAndTick());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.Found(mesh, MeshSmall));
    CHECK(port.MeshValid());
    CHECK(!port.Tick());

    // 컴포넌트를 지우면 참이고, 다시 만들면 원천 차례를 건너뛴다.
    REQUIRE(rig.world->DestroyComponent(mesh));
    REQUIRE(rig.Tick());
    CHECK(port.Tick());
    port.Rebuild();
    CHECK(port.Found(ObjectHandle{}, 0));
    CHECK(!port.Tick());
}

// 변환: 초기화는 이전 = 지금(dt 0). 다음 World 프레임의 첫 앞 tick이 지금을 이전으로 옮기고 dt를
// 프레임 dt로 두며, 같은 프레임의 다음 앞 tick은 이전을 옮기지 않고 지금만 다시 읽는다.
TEST(EnginePlumeSkeletalMeshFind_Transforms) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle actor = rig.SpawnActor();
    const ObjectHandle mesh = rig.AddSkeletal(actor, MeshBody);
    REQUIRE(!mesh.IsNull());
    const Transform first(Quatd::Identity(), Vec3d(1.0, 2.0, 3.0), Vec3d(1.0, 1.0, 1.0));
    const Transform second(Quatd::Identity(), Vec3d(4.0, 5.0, 6.0), Vec3d(1.0, 1.0, 1.0));
    const Transform third(Quatd::Identity(), Vec3d(7.0, 8.0, 9.0), Vec3d(1.0, 1.0, 1.0));
    REQUIRE(rig.Place(mesh, first));
    REQUIRE(rig.SettleAndTick());
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
    settings.sourceComponent = mesh;
    SkinnedPortInstance port(rig.allocator, Move(settings), instance);
    REQUIRE(port.MeshValid());
    const SkeletalMeshPortInstanceData& state = port.State();
    CHECK(state.transform.m[12] == 1.0f);
    CHECK(state.prevTransform.m[12] == 1.0f);
    CHECK(state.frameDeltaSeconds == 0.0f);

    REQUIRE(rig.Tick());
    REQUIRE(rig.Place(mesh, second));
    CHECK(!port.Tick());
    CHECK(state.prevTransform.m[12] == 1.0f);
    CHECK(state.transform.m[12] == 4.0f);
    CHECK(state.transform.m[14] == 6.0f);
    CHECK(state.frameDeltaSeconds == static_cast<float>(SkinnedFrameSeconds));

    REQUIRE(rig.Place(mesh, third));
    CHECK(!port.Tick());
    CHECK(state.prevTransform.m[12] == 1.0f);
    CHECK(state.transform.m[12] == 7.0f);
}

// 변환(tile): 메시 컴포넌트가 없어도 tile offset을 더한다(효과 tile (3, −1, 0) — UE 시스템 변환도
// tile 상대라 같은 뜻, StaticMesh 포트와 같음).
TEST(EnginePlumeSkeletalMeshFind_TransformTile) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const double tile = static_cast<double>(PlumeLwcTileSize);
    const Vec3d distant(3.4 * tile, -1.2 * tile, 0.0);
    PlumeSystemInstance* instance =
        rig.AddEffect(ObjectHandle{}, Transform(Quatd::Identity(), distant, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(instance != nullptr);
    REQUIRE((rig.Tick() && rig.Tick()));
    SkinnedPortInstance port(rig.allocator, SkinnedSettings(rig, Mode::Default), instance);
    REQUIRE(port.live);
    CHECK(!port.State().componentValid);
    const Vec3d tileOrigin = Vec3d(instance->LwcTile()) * tile;
    CHECK(tileOrigin == Vec3d(3.0 * tile, -1.0 * tile, 0.0));
    const Vec3d local = distant - tileOrigin;
    CHECK(port.State().transform.m[12] == static_cast<float>(local.x));
    CHECK(port.State().transform.m[13] == static_cast<float>(local.y));
}

} // namespace engine_plume_skeletal_mesh_find_tests_file
