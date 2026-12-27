#include "../../PoseRetarget/Tests/RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Ai/Tests/AiCookedSceneSupport.h>
#include <AnimationGraph/AnimationNodeInputs.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetargetAnimation/PoseRetargetAnimationModule.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.generated.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.h>
#include <PoseRetargetAnimation/PoseRetargetInput.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// PoseRetargetComponent가 쿠킹한 에셋을 읽고 프로필을 켜는
// 시험이다(Docs/Design/PoseRetarget 5.3절). 읽는 순서는 모두 시험이 정한다.
namespace pose_retarget_component_asset_tests {

using namespace rocks;
using pose_retarget_fixture::TestLiftStepDefinition;
using retarget_test::RetargetProfileScene;
using test::ai_cooked::AiCookedScene;
using test::ai_cooked::FrameSeconds;

constexpr uint64 RetargetNumber =
    RetargetProfileScene::AssetNumber + RetargetProfileScene::RetargetPackage;
constexpr uint64 RigNumber = RetargetProfileScene::AssetNumber;
constexpr uint64 MissingNumber = 0x505299;

// step "Lift" 하나와, 그 LOD를 1과 2로 바꾸는 프로필 "One"과 "Two"가 있는 에셋이다. 켠 프로필은
// 사본의 LOD로 알아본다. 기본은 plainLod다.
struct LiftContent : RetargetProfileScene {
    explicit LiftContent(int32 plainLod) noexcept : RetargetProfileScene(PackageKind::Cooked) {
        auto* const lift = AddStep<TestLiftStepDefinition>();
        if (!ready) {
            return;
        }

        lift->name = Intern("Lift");
        lift->bone = Intern("head");
        lift->lodLimit = plainLod;
        Override(AddProfile("One"), "Lift", "", "lodLimit", "1");
        Override(AddProfile("Two"), "Lift", "", "lodLimit", "2");
    }

    // 세 패키지를 cooked에 넣고 읽을 수 있게 한다.
    bool Publish(AiCookedScene& cooked) noexcept {
        for (usize index = 0; ready && index < PackageCount; ++index) {
            auto package = registry.TryPin<Package>(access, packages[index].Handle());
            ready = package && cooked.Add(Move(package.Value()), AssetNumber + index);
        }

        ready = ready && cooked.Publish();
        return ready;
    }
};

// 읽는 World와, 메시 하나가 있는 Actor다.
struct AssetWorld {
    static constexpr int32 PlainLod = 5;

    explicit AssetWorld(bool refreshable = false) noexcept
        : content(PlainLod), cooked(content.env, 0x5052434f4d50ull) {
        cooked.refreshable = refreshable;
        ready = content.ready && RegisterWorldIntegrationTypes(content.env.modules) &&
                RegisterPoseRetargetAnimationTypes(content.env.modules) &&
                content.Publish(cooked) && StartWorld();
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
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type()};
        WorldDesc desc;
        desc.name = "PoseRetargetAsset";
        desc.context = {0x505241535345ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.objects.names = &content.body.names;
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
        const auto added = spawned ? world->AddComponent<SkeletalMeshComponent>(spawned.Value())
                                   : Result<ObjectHandle>::Failure(spawned.Error());
        actor = spawned ? spawned.Value() : ObjectHandle{};
        mesh = added ? added.Value() : ObjectHandle{};
        return added.IsOk();
    }

    ObjectHandle AddComponent() noexcept {
        const auto added = world->AddComponent<PoseRetargetComponent>(actor);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void Change(ObjectHandle component, Body&& change) noexcept {
        CHECK(world->With<PoseRetargetComponent>(component, change));
    }

    // number가 0이면 비운다.
    bool Assign(ObjectHandle component, uint64 number) noexcept {
        SoftObjectRef<PoseRetarget> reference(allocator);
        bool isSet = number == 0 || reference.TryAssign(asset_test::FixedId(number), {}).IsOk();
        Change(component, [&](PoseRetargetComponent& c) noexcept {
            isSet = isSet && c.SetRetarget(reference).IsOk();
        });
        return isSet;
    }

    bool IsPending(ObjectHandle component) noexcept {
        bool isPending = false;
        Change(component, [&](const PoseRetargetComponent& c) noexcept {
            isPending = c.IsRetargetLoadPending();
        });
        return isPending;
    }

    bool Settle() noexcept {
        return cooked.Settle() && world->Tick(FrameSeconds).IsOk();
    }

    // 노드가 받을 것이다.
    PoseRetargetInput Given(ObjectHandle component) noexcept {
        PoseRetargetInput given;
        CHECK(world->With<SkeletalMeshComponent>(
            mesh, [&](const SkeletalMeshComponent& toMesh) noexcept {
                Change(component, [&](PoseRetargetComponent& c) noexcept {
                    AnimationNodeInputs inputs;
                    c.ProvideAnimationInputs(toMesh, inputs);
                    const auto* const found = inputs.Find<PoseRetargetInput>();
                    REQUIRE(found != nullptr);
                    given = *found;
                });
            }));
        return given;
    }

    // 준 사본의 LOD다. 준 것이 없으면 NoTemplate이다.
    int32 LodOf(ObjectHandle component) noexcept {
        const PoseRetargetInput given = Given(component);
        return given.retarget && given.retarget->steps.Size() == 1
                   ? given.retarget->steps[0].lodLimit
                   : NoTemplate;
    }

    // names의 프로필을 켠다.
    ErrorCode SetProfiles(ObjectHandle component,
                          std::initializer_list<StringView> names) noexcept {
        Array<Name> profiles(allocator);
        for (const StringView name : names) {
            CHECK(profiles.TryPushBack(content.Intern(name)));
        }

        ErrorCode error = ErrorCode::None;
        Change(component, [&](PoseRetargetComponent& c) noexcept {
            const auto set = c.SetProfiles(profiles.View());
            error = set ? ErrorCode::None : set.Error();
        });
        return error;
    }

    static constexpr int32 NoTemplate = -100;

    SystemAllocator allocator;
    LiftContent content;
    AiCookedScene cooked;
    UniquePtr<World> world;
    ObjectHandle actor;
    ObjectHandle mesh;
    bool ready = false;
};

TEST(PoseRetargetComponentAsset_LoadsAndShares) {
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.AddComponent();
    const ObjectHandle second = scene.AddComponent();
    CHECK(scene.LodOf(first) == AssetWorld::NoTemplate);
    REQUIRE((scene.Assign(first, RetargetNumber) && scene.Assign(second, RetargetNumber)));
    CHECK(scene.IsPending(first) && scene.LodOf(first) == AssetWorld::NoTemplate);
    REQUIRE(scene.Settle());
    CHECK(!scene.IsPending(first) && !scene.IsPending(second));
    CHECK(scene.LodOf(first) == AssetWorld::PlainLod);
    const PoseRetargetInput given = scene.Given(first);
    CHECK(!given.retargetAsset.IsNull());
    CHECK(scene.Given(second).retarget.Get() == given.retarget.Get());
    CHECK(scene.Given(second).retargetAsset == given.retargetAsset);

    // 올라와 있는 에셋은 바로 쓴다.
    const ObjectHandle late = scene.AddComponent();
    REQUIRE(scene.Assign(late, RetargetNumber));
    CHECK(!scene.IsPending(late));
    CHECK(scene.Given(late).retarget.Get() == given.retarget.Get());

    REQUIRE(scene.Assign(late, 0));
    CHECK(!scene.Given(late).retarget && scene.Given(late).retargetAsset.IsNull());
    CHECK(scene.LodOf(first) == AssetWorld::PlainLod);
}

TEST(PoseRetargetComponentAsset_SwitchesProfiles) {
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.AddComponent();
    const ObjectHandle second = scene.AddComponent();
    CHECK(scene.SetProfiles(first, {"One"}) == ErrorCode::NotReady);
    REQUIRE((scene.Assign(first, RetargetNumber) && scene.Assign(second, RetargetNumber)));
    // 읽는 중에 고르면 읽은 뒤에 켠다.
    CHECK(scene.SetProfiles(first, {"One"}) == ErrorCode::None);
    REQUIRE(scene.Settle());
    CHECK(scene.LodOf(first) == 1 && scene.LodOf(second) == AssetWorld::PlainLod);

    CHECK(scene.SetProfiles(first, {"One", "Two"}) == ErrorCode::None);
    CHECK(scene.LodOf(first) == 2);
    CHECK(scene.SetProfiles(second, {"One", "Two"}) == ErrorCode::None);
    CHECK(scene.Given(first).retarget.Get() == scene.Given(second).retarget.Get());
    CHECK(scene.SetProfiles(first, {}) == ErrorCode::None);
    CHECK(scene.LodOf(first) == AssetWorld::PlainLod);
    CHECK(scene.SetProfiles(first, {"Two"}) == ErrorCode::None);
    scene.Change(first, [](PoseRetargetComponent& c) noexcept { CHECK(c.ResetProfiles()); });
    CHECK(scene.LodOf(first) == AssetWorld::PlainLod);

    // 같은 에셋을 다시 주면 켠 것이 남고, 다른 것으로 바꾸면 잊는다.
    CHECK(scene.SetProfiles(first, {"Two"}) == ErrorCode::None);
    REQUIRE(scene.Assign(first, RetargetNumber));
    CHECK(scene.LodOf(first) == 2);
    REQUIRE((scene.Assign(first, 0) && scene.Assign(first, RetargetNumber)));
    CHECK(scene.LodOf(first) == AssetWorld::PlainLod);
}

// 읽지 못하면 알리고 노드의 에셋을 쓴다.
TEST(PoseRetargetComponentAsset_FallsBackToTheNode) {
    test::script_world::Logs logs;
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = scene.AddComponent();
    REQUIRE((scene.Assign(component, RetargetNumber) && scene.Settle()));
    CHECK(scene.LodOf(component) == AssetWorld::PlainLod);
    const auto before = logs.Warnings();
    for (const uint64 number : {MissingNumber, RigNumber}) {
        REQUIRE(scene.Assign(component, number));
        // 읽는 동안에는 쓰던 것을 그대로 쓴다.
        CHECK(!scene.IsPending(component) || scene.LodOf(component) == AssetWorld::PlainLod);
        REQUIRE(scene.Settle());
        CHECK(!scene.IsPending(component));
        CHECK(scene.LodOf(component) == AssetWorld::NoTemplate);
        CHECK(logs.Contains("failed to load"));
        REQUIRE((scene.Assign(component, RetargetNumber) && scene.Settle()));
        CHECK(scene.LodOf(component) == AssetWorld::PlainLod);
    }

    CHECK(logs.Warnings() >= before + 2);
}

// 읽는 중에 에셋을 바꾸면 마지막에 준 것만 쓴다.
TEST(PoseRetargetComponentAsset_TheLastRequestWins) {
    test::script_world::Logs logs;
    AssetWorld scene;
    REQUIRE(scene.ready);
    const auto before = logs.Warnings();
    const ObjectHandle emptied = scene.AddComponent();
    REQUIRE(scene.Assign(emptied, RetargetNumber));
    CHECK(scene.IsPending(emptied));
    REQUIRE(scene.Assign(emptied, 0));
    CHECK(!scene.IsPending(emptied));
    // RigNumber는 다른 종류의 에셋이라, 다 읽으면 경고한다.
    const ObjectHandle good = scene.AddComponent();
    REQUIRE(scene.Assign(good, RigNumber));
    CHECK(scene.IsPending(good));
    REQUIRE(scene.Assign(good, RetargetNumber));
    REQUIRE(scene.Settle());
    CHECK((!scene.IsPending(good) && scene.LodOf(good) == AssetWorld::PlainLod));
    CHECK(scene.LodOf(emptied) == AssetWorld::NoTemplate);
    CHECK(logs.Warnings() == before);
}

// 에셋을 다시 저장하면 새 사본을 쓴다. 켠 프로필은 그대로다.
TEST(PoseRetargetComponentAsset_FollowsTheNewVersion) {
    constexpr int32 NewLod = 7;
    LiftContent newContent(NewLod);
    AiCookedScene newVersion(newContent.env, 0x5052434f4d51ull);
    REQUIRE((newContent.ready && newContent.Publish(newVersion)));
    {
        AssetWorld scene(true);
        REQUIRE(scene.ready);
        const ObjectHandle plain = scene.AddComponent();
        const ObjectHandle chosen = scene.AddComponent();
        REQUIRE((scene.Assign(plain, RetargetNumber) && scene.Assign(chosen, RetargetNumber)));
        REQUIRE(scene.Settle());
        CHECK(scene.SetProfiles(chosen, {"Two"}) == ErrorCode::None);
        const auto old = scene.Given(chosen).retarget;
        CHECK(scene.LodOf(plain) == AssetWorld::PlainLod && scene.LodOf(chosen) == 2);

        REQUIRE(scene.cooked.Save(newVersion, RetargetNumber));
        // 게임에서는 렌더 장면이 프레임마다 부른다.
        scene.world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
        REQUIRE(scene.Settle());
        CHECK(scene.LodOf(plain) == NewLod);
        CHECK(scene.LodOf(chosen) == 2);
        CHECK(scene.Given(chosen).retarget.Get() != old.Get());
        // 새 판에서도 바꿀 수 있다.
        CHECK(scene.SetProfiles(chosen, {}) == ErrorCode::None);
        CHECK(scene.LodOf(chosen) == NewLod);
    }

    CHECK(newVersion.manager->Shutdown());
}

// World에서 빠진 컴포넌트는 에셋을 놓고, 읽는 중에 빠져도 나중에 받지 않는다.
TEST(PoseRetargetComponentAsset_LetsGoWhenRemoved) {
    AssetWorld scene;
    REQUIRE(scene.ready);
    const ObjectHandle loading = scene.AddComponent();
    REQUIRE(scene.Assign(loading, RetargetNumber));
    REQUIRE(scene.world->DestroyComponent(loading));
    REQUIRE(scene.Settle());

    const ObjectHandle loaded = scene.AddComponent();
    REQUIRE((scene.Assign(loaded, RetargetNumber) && scene.Settle()));
    // 에셋의 사본과 컴포넌트가 함께 붙들고 있다가, 빠지면 시험만 남는다.
    const auto made = scene.Given(loaded).retarget;
    CHECK(made.UseCount() > 1);
    REQUIRE(scene.world->DestroyComponent(loaded));
    REQUIRE((scene.Settle() && scene.world->Tick(FrameSeconds)));
    CHECK(made.UseCount() == 1);
}

} // namespace pose_retarget_component_asset_tests
