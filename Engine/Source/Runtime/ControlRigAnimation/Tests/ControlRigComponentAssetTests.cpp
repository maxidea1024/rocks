#include "ControlRigComponentScene.h"

#include <Ai/Tests/AiCookedSceneSupport.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/RigProgramFile.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <World/Level.generated.h>
#include <World/Level.h>

#include <Base/InitializerList.h>

// ControlRigComponent가 쿠킹한 rig를 읽고, 이은 것을 저장하는 시험이다(Docs/Design/ControlRig
// 12.6절). 읽는 순서는 모두 시험이 정한다.
namespace rocks::test {
namespace control_rig_component_asset_tests_file {

using namespace control_rig_component_fixture;
using ai_cooked::AiCookedScene;

constexpr uint64 RigNumber = 0x435247;
// 컴파일하지 않은 rig다.
constexpr uint64 EmptyNumber = RigNumber + 1;
// RigNumber와 내용이 같은 다른 rig다.
constexpr uint64 OtherNumber = RigNumber + 2;
constexpr uint64 MissingNumber = RigNumber + 9;

// 본 "arm"이 height에 있고 컨트롤 "dial"과 변수 "speed"가 있는 rig 둘과 컴파일하지 않은 rig다.
struct RigContent {
    explicit RigContent(double height) noexcept : env(&names) {
        ready = names.Initialize() && env.Ready() && RegisterControlRigTypes(env.modules).IsOk();
        for (usize index = 0; ready && index < PackageCount; ++index) {
            ready = Make(index, height);
        }
    }

    RigContent(const RigContent&) = delete;
    RigContent& operator=(const RigContent&) = delete;

    Name Text(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    bool Make(usize index, double height) noexcept {
        ObjectRegistry& registry = *env.source;
        const auto access = registry.OwnerAccess();
        ConstructionContext transaction(registry, access);
        auto package =
            NewPackage(transaction, asset_test::FixedId(RigNumber + index), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const auto asset =
            NewRepresentativeAsset(transaction, package.Value(), GeneratedType<ControlRig>::Id());
        if (!asset) {
            return false;
        }

        auto root = transaction.Commit();
        if (!root) {
            return false;
        }

        packages[index] = Move(root.Value());
        ControlRig* const rig = asset_test::Pointer<ControlRig>(registry, asset.Value());
        ControlRigElement arm(env.allocator);
        arm.kind = RigElementKind::Bone;
        arm.name = Text("arm");
        arm.transform = At(0.0, 0.0, height);
        ControlRigElement dial(env.allocator);
        dial.kind = RigElementKind::Control;
        dial.name = Text("dial");
        ControlRigControl settings(env.allocator);
        settings.name = dial.name;
        settings.type = RigControlType::Float;
        if (rig == nullptr || !rig->elements.TryPushBack(Move(arm)) ||
            !rig->elements.TryPushBack(Move(dial)) || !rig->controls.TryPushBack(Move(settings))) {
            return false;
        }

        if (RigNumber + index == EmptyNumber) {
            return true;
        }

        rig_test::RigTestTables tables(env.allocator);
        (void)tables.Variable(Text("speed"), tables.Number(1.0), true);
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        return WriteRigProgram(tables.View(), names, rig->program).IsOk();
    }

    bool Publish(AiCookedScene& cooked) noexcept {
        ObjectRegistry& registry = *env.source;
        for (usize index = 0; ready && index < PackageCount; ++index) {
            auto package =
                registry.TryPin<Package>(registry.OwnerAccess(), packages[index].Handle());
            ready = package && cooked.Add(Move(package.Value()), RigNumber + index);
        }

        ready = ready && cooked.Publish();
        return ready;
    }

    static constexpr usize PackageCount = 3;

    SystemAllocator allocator;
    NamePool names{allocator};
    asset_test::AssetEnv env;
    RootRef<Object> packages[PackageCount];
    bool ready = false;
};

struct AssetWorld {
    static constexpr double Height = 10.0;

    explicit AssetWorld(bool refreshable = false) noexcept
        : content(Height), cooked(content.env, 0x43524947434full) {
        cooked.refreshable = refreshable;
        ready = content.ready && RegisterWorldIntegrationTypes(content.env.modules) &&
                RegisterAnimationGraphTypes(content.env.modules) &&
                RegisterControlRigAnimationTypes(content.env.modules) && content.Publish(cooked) &&
                StartWorld();
    }

    ~AssetWorld() {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (cooked.manager) {
            CHECK(cooked.manager->Shutdown());
            cooked.manager.Reset();
        }
    }

    AssetWorld(const AssetWorld&) = delete;
    AssetWorld& operator=(const AssetWorld&) = delete;

    bool StartWorld() noexcept {
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type(),
                                                 ControlRigDriverSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ControlRigAsset";
        desc.context = {0x435249474153ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.objects.names = &content.names;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, content.env.types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        if (!world->Initialize() ||
            !world->GetSubsystem<ComponentAssetLoader>()->BindManager(*cooked.manager) ||
            !world->BeginPlay()) {
            return false;
        }

        const auto spawned = world->SpawnActor<Actor>();
        actor = spawned ? spawned.Value() : ObjectHandle{};
        return spawned.IsOk();
    }

    ObjectHandle AddRig() noexcept {
        const auto added = world->AddComponent<ControlRigComponent>(actor);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void With(ObjectHandle component, Body&& body) noexcept {
        CHECK(world->With<ControlRigComponent>(component, body));
    }

    // number가 0이면 비운다.
    bool Assign(ObjectHandle component, uint64 number) noexcept {
        SoftObjectRef<ControlRig> reference(allocator);
        bool isSet = number == 0 || reference.TryAssign(asset_test::FixedId(number), {}).IsOk();
        With(component, [&](ControlRigComponent& rig) noexcept {
            isSet = isSet && rig.SetRig(reference).IsOk();
        });
        return isSet;
    }

    bool IsPending(ObjectHandle component) noexcept {
        bool isPending = false;
        With(component,
             [&](const ControlRigComponent& rig) noexcept { isPending = rig.IsRigLoadPending(); });
        return isPending;
    }

    bool Settle() noexcept {
        return cooked.Settle() && world->Tick(FrameSeconds).IsOk();
    }

    // "arm"의 높이다. rig가 없으면 NoRig다.
    double HeightOf(ObjectHandle component) noexcept {
        double height = NoRig;
        With(component, [&](const ControlRigComponent& rig) noexcept {
            const auto read = rig.ElementTransform({RigElementKind::Bone, content.Text("arm")},
                                                   ControlRigSpace::Component);
            height = read ? read.Value().translation.z : height;
        });
        return height;
    }

    // 변수와 컨트롤을 준다.
    ErrorCode Give(ObjectHandle component, double speed, double dial) noexcept {
        ErrorCode error = ErrorCode::None;
        With(component, [&](ControlRigComponent& rig) noexcept {
            const auto first = rig.ScriptSetVariableFloat("speed", speed);
            const auto second = rig.ScriptSetControlFloat("dial", dial);
            error = !first ? first.Error() : !second ? second.Error() : ErrorCode::None;
            CHECK(first.IsOk() == second.IsOk());
        });
        return error;
    }

    bool Has(ObjectHandle component, double speed, double dial) noexcept {
        bool isSame = false;
        With(component, [&](const ControlRigComponent& rig) noexcept {
            const auto first = rig.ScriptVariableFloat("speed");
            const auto second = rig.ScriptControlFloat("dial");
            isSame = first && second && *first == speed && *second == dial;
        });
        return isSame;
    }

    static constexpr double NoRig = -1.0;

    SystemAllocator allocator;
    RigContent content;
    AiCookedScene cooked;
    UniquePtr<World> world;
    ObjectHandle actor;
    bool ready = false;
};

TEST(ControlRigComponentAsset_LoadsAndRuns) {
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.AddRig();
    REQUIRE(scene.Assign(first, RigNumber));
    CHECK((scene.IsPending(first) && scene.HeightOf(first) == AssetWorld::NoRig));
    REQUIRE(scene.Settle());
    CHECK((!scene.IsPending(first) && scene.HeightOf(first) == AssetWorld::Height));
    // 올라와 있는 에셋은 기다리지 않는다.
    const ObjectHandle late = scene.AddRig();
    REQUIRE(scene.Assign(late, RigNumber));
    CHECK(!scene.IsPending(late));
    REQUIRE(scene.world->Tick(FrameSeconds));
    CHECK(scene.HeightOf(late) == AssetWorld::Height);
    REQUIRE(scene.Assign(late, 0));
    CHECK(scene.HeightOf(late) == AssetWorld::NoRig);
    REQUIRE(scene.world->Tick(FrameSeconds));
    CHECK(scene.HeightOf(first) == AssetWorld::Height);
}

// 읽지 못하면 알리고 돌지 않는다. 다시 고르면 돈다.
TEST(ControlRigComponentAsset_ReportsWhatItCannotRead) {
    script_world::Logs logs;
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = scene.AddRig();
    for (const uint64 number : {MissingNumber, EmptyNumber}) {
        REQUIRE((scene.Assign(component, RigNumber) && scene.Settle()));
        CHECK(scene.HeightOf(component) == AssetWorld::Height);
        const auto before = logs.Warnings();
        REQUIRE((scene.Assign(component, number) && scene.Settle()));
        CHECK(!scene.IsPending(component));
        CHECK(scene.HeightOf(component) == AssetWorld::NoRig);
        CHECK(logs.Contains("failed to load"));
        CHECK(logs.Warnings() > before);
        // 같은 것을 다시 주면 다시 읽어 본다.
        const auto failed = logs.Warnings();
        REQUIRE((scene.Assign(component, number) && scene.Settle()));
        CHECK(logs.Warnings() > failed);
    }
}

// 읽는 중에 바꾸거나 지우면 마지막에 준 것만 쓴다.
TEST(ControlRigComponentAsset_TheLastRequestWins) {
    script_world::Logs logs;
    AssetWorld scene;
    REQUIRE(scene.ready);
    const auto before = logs.Warnings();
    const ObjectHandle emptied = scene.AddRig();
    REQUIRE((scene.Assign(emptied, RigNumber) && scene.Assign(emptied, 0)));
    CHECK(!scene.IsPending(emptied));
    const ObjectHandle changed = scene.AddRig();
    REQUIRE((scene.Assign(changed, EmptyNumber) && scene.Assign(changed, RigNumber)));
    const ObjectHandle removed = scene.AddRig();
    REQUIRE(scene.Assign(removed, RigNumber));
    REQUIRE(scene.world->DestroyComponent(removed));
    REQUIRE(scene.Settle());
    CHECK(scene.HeightOf(changed) == AssetWorld::Height);
    CHECK(scene.HeightOf(emptied) == AssetWorld::NoRig);
    CHECK(logs.Warnings() == before);
}

// 에셋을 다시 저장하면 새 rig로 다시 연결한다.
TEST(ControlRigComponentAsset_FollowsTheNewVersion) {
    constexpr double NewHeight = 70.0;
    RigContent newContent(NewHeight);
    AiCookedScene newVersion(newContent.env, 0x435249474350ull);
    REQUIRE((newContent.ready && newContent.Publish(newVersion)));
    {
        AssetWorld scene(true);
        REQUIRE(scene.ready);
        const ObjectHandle component = scene.AddRig();
        REQUIRE((scene.Assign(component, RigNumber) && scene.Settle()));
        CHECK(scene.HeightOf(component) == AssetWorld::Height);
        CHECK(scene.Give(component, 3.0, 4.0) == ErrorCode::None);
        REQUIRE(scene.cooked.Save(newVersion, RigNumber));
        // 게임에서는 렌더 장면이 프레임마다 부른다.
        scene.world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
        REQUIRE(scene.Settle());
        CHECK(scene.HeightOf(component) == NewHeight);
        // 게임이 준 값은 새 판에도 들어간다.
        CHECK(scene.Has(component, 3.0, 4.0));
    }

    CHECK(newVersion.manager->Shutdown());
}

// 읽는 동안 준 값은 다 읽으면 들어간다. 다른 rig를 고르면 잊는다.
TEST(ControlRigComponentAsset_ValuesWaitForTheRig) {
    script_world::Logs logs;
    AssetWorld scene;
    REQUIRE(scene.ready);
    const auto before = logs.Warnings();
    const ObjectHandle component = scene.AddRig();
    CHECK(scene.Give(component, 3.0, 4.0) == ErrorCode::NotReady);
    REQUIRE(scene.Assign(component, RigNumber));
    REQUIRE(scene.IsPending(component));
    CHECK(scene.Give(component, 2.0, 2.0) == ErrorCode::None);
    CHECK(scene.Give(component, 3.0, 4.0) == ErrorCode::None);
    CHECK(!scene.Has(component, 3.0, 4.0));
    REQUIRE(scene.Settle());
    CHECK(scene.Has(component, 3.0, 4.0));

    // 다른 rig를 읽는 동안에는 앞의 rig가 돌고, 준 값은 둘 다에 들어간다.
    REQUIRE(scene.Assign(component, OtherNumber));
    REQUIRE(scene.IsPending(component));
    CHECK(scene.Has(component, 3.0, 4.0));
    scene.With(component, [](ControlRigComponent& rig) noexcept {
        CHECK(rig.ScriptSetVariableFloat("speed", 5.0));
    });
    CHECK(scene.Has(component, 5.0, 4.0));
    REQUIRE(scene.Settle());
    // dial은 앞의 rig에 준 것이라 처음 값이다.
    CHECK(scene.Has(component, 5.0, 0.0));
    CHECK(logs.Warnings() == before);

    // 읽지 못한 rig와 비운 rig에는 줄 수 없다.
    REQUIRE((scene.Assign(component, MissingNumber) && scene.Settle()));
    CHECK(scene.Give(component, 3.0, 4.0) == ErrorCode::NotReady);
    REQUIRE((scene.Assign(component, RigNumber) && scene.Settle()));
    CHECK(scene.Has(component, 1.0, 0.0));
    REQUIRE(scene.Assign(component, 0));
    CHECK(scene.Give(component, 3.0, 4.0) == ErrorCode::NotReady);
}

// --- 저장 ---

TEST(ControlRigComponentAsset_SavesItsLinks) {
    ComponentScene scene;
    REQUIRE(scene.Start(WorldKind::Editor));
    World& world = *scene.world;
    const auto level = world.CreateLevel("Rigs");
    REQUIRE(level);
    SpawnParams options;
    options.level = level.Value();
    const auto actor = world.SpawnActor<Actor>(options);
    REQUIRE(actor);
    const auto added = world.AddComponent<ControlRigComponent>(actor.Value());
    REQUIRE(added);
    ControlRigLink link = scene.Input("Hand", RigElementKind::Control, "hook");
    link.space = ControlRigLinkSpace::Component;
    link.instance = 3;
    link.weight = 0.25f;
    link.offset = Placed(At(1.0, 2.0, 3.0));
    link.usesOtherActor = true;
    link.actor = WeakObjectRef<Actor>(actor.Value());
    ControlRigMeshLink meshLink;
    meshLink.componentName = scene.Text("Body");
    meshLink.direction = ControlRigLinkDirection::Input;
    meshLink.space = ControlRigLinkSpace::World;
    meshLink.linksCurves = false;
    meshLink.usesOtherActor = true;
    meshLink.actor = WeakObjectRef<Actor>(actor.Value());
    scene.WithRig(added.Value(), [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.AddLink(link));
        CHECK(rig.AddLink(scene.Output("Arm", RigElementKind::Bone, "arm")));
        CHECK(rig.AddMeshLink(meshLink));
        CHECK(rig.AddMeshLink(ControlRigMeshLink{}));
        rig.updatesOnTick = false;
        rig.resetsToInitial = false;
    });
    auto saved = SaveObjectGraph(scene.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(saved);

    RegistryOptions registryOptions;
    registryOptions.names = &scene.names;
    ObjectRegistry loaded(scene.allocator, scene.types, {0x43524c4full, 2}, registryOptions);
    const auto access = loaded.OwnerAccess();
    const auto root =
        LoadObjectGraph(scene.allocator, loaded, scene.types, access, saved.Value().View());
    REQUIRE(root);
    const Level* const read = asset_test::Pointer<Level>(loaded, root.Value().Handle());
    REQUIRE((read != nullptr && read->Actors().Size() == 2));
    const ObjectHandle readActor = read->Actors()[1];
    const Actor* const owner = asset_test::Pointer<Actor>(loaded, readActor);
    REQUIRE((owner != nullptr && owner->Components().Size() == 1));
    const auto* const rig =
        asset_test::Pointer<ControlRigComponent>(loaded, owner->Components()[0]);
    REQUIRE((rig != nullptr && rig->Links().Size() == 2));
    CHECK((!rig->updatesOnTick && !rig->resetsToInitial));
    const ControlRigLink& first = rig->Links()[0];
    CHECK(first.direction == ControlRigLinkDirection::Input);
    CHECK((first.componentName == link.componentName && first.element == link.element));
    CHECK((first.elementKind == link.elementKind && first.space == link.space));
    CHECK((first.instance == 3 && first.weight == 0.25f && first.usesOtherActor));
    CHECK(NearTransform(first.offset.ToTransform3d(), link.offset.ToTransform3d()));
    CHECK(first.actor.Handle() == readActor);
    CHECK(rig->Links()[1].direction == ControlRigLinkDirection::Output);
    REQUIRE(rig->MeshLinks().Size() == 2);
    const ControlRigMeshLink& mesh = rig->MeshLinks()[0];
    CHECK((mesh.componentName == meshLink.componentName && mesh.direction == meshLink.direction));
    CHECK((mesh.space == meshLink.space && !mesh.linksCurves && mesh.usesOtherActor));
    CHECK(mesh.actor.Handle() == readActor);
    CHECK((rig->MeshLinks()[1].componentName.IsNone() && rig->MeshLinks()[1].linksCurves));
}

} // namespace control_rig_component_asset_tests_file
} // namespace rocks::test
