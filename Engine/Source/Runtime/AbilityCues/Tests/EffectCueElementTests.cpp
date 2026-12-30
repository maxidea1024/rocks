#include "CuePlayTestSupport.h"

#include "../../EnginePlume/Tests/EnginePlumeTestSupport.h"

#include <AbilityCues/EffectCueElement.generated.h>
#include <AbilityCues/EffectCueElement.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Localization/CultureTag.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystemInstance.h>

// 연출의 이펙트 항목 시험이다(Docs/Design/Abilities 8.4절).
namespace rocks::test {

namespace effect_cue_element_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView AmountName = "User.Amount";
constexpr StringView StateName = "User.State";
constexpr float DefaultAmount = 9.0f;
constexpr double PlaceTolerance = 1e-6;
// 없애 달라고 한 이펙트와 그 Actor가 다 치워지는 프레임 수다.
constexpr uint32 CleanupFrames = 3;

struct EffectCueOptions {
    // 거짓이면 이펙트를 그리지 않는 World다.
    bool hasPlume = true;
    // 거짓이면 연출의 bundle에 시스템이 없다.
    bool inBundle = true;
    // 참이면 이펙트가 시스템을 스스로 읽는다. 시스템에 실행 데이터가 없으므로 늘 실패한다.
    bool loads = false;
    // 참이면 시스템의 한국어 판 korean이 있다.
    bool isLocalized = false;
};

// Plume 시스템 하나와 그것을 내는 연출이 있는 장면이다. 시스템의 실행 데이터는 읽는 대신 Ready가
// 넣는다.
struct EffectCueScene {
    explicit EffectCueScene(List list, const EffectCueOptions& given = {}) noexcept
        : options(given), types{PlumeWorldSubsystem::Type(), ComponentAssetLoader::Type()},
          scene(WorldKind::Game, Types()) {
        if (!RegisterEnginePlumeTypes(scene.world.modules)) {
            platform::Fatal("Test effect types could not be registered");
        }

        const ObjectHandle made = scene.assets.Representative(TypeIdOf<PlumeSystem>());
        system = scene.assets.Get<PlumeSystem>(made).Id();
        members[0] = scene.LastPackage();
        if (options.isLocalized) {
            korean =
                scene.assets.Get<PlumeSystem>(scene.assets.Representative(TypeIdOf<PlumeSystem>()))
                    .Id();
            if (!scene.cooked.MakeVariant(members[0], "ko", scene.LastPackage())) {
                platform::Fatal("Test effect could not have a variant");
            }
        }

        cue =
            scene.Cue(Heavy, options.inBundle ? Span<const uint64>(members) : Span<const uint64>());
        element = &scene.assets.AddElementOf<EffectCueElement>(cue, list);
        if (!element->system.TryAssign(system, StringView())) {
            platform::Fatal("Test cue could not refer to its effect");
        }
    }

    void Open() noexcept {
        scene.Publish();
        if (options.loads && !scene.world.world->GetSubsystem<ComponentAssetLoader>()->BindManager(
                                 *scene.cooked.manager)) {
            platform::Fatal("Test effects could not load their systems");
        }

        if (options.isLocalized) {
            Speak("ko");
        }

        scene.Settle();
        actor = scene.SpawnAt({});
        component = scene.world.Give(actor);
    }

    // 에셋의 언어를 바꾼다.
    void Speak(StringView language) noexcept {
        const auto culture = CultureTag::Parse(language);
        if (!culture || !scene.cooked.manager->SetAssetCulture(culture.Value())) {
            platform::Fatal("Test culture could not be changed");
        }
    }

    // 에셋까지 읽은 다음 프레임이다.
    bool Frame() noexcept {
        if (!scene.world.Frame()) {
            return false;
        }

        scene.Settle();
        return scene.world.Frame();
    }

    // World에 하나뿐인 이펙트다. 없거나 여럿이면 null이다.
    ObjectHandle Effect() noexcept {
        World& world = *scene.world.world;
        ObjectHandle only;
        usize count = 0;
        world.ForEachActor([&](ObjectHandle each) noexcept {
            const ObjectHandle found = world.FindComponent<EffectComponent>(each);
            if (!found.IsNull() && !world.IsPendingDestroy(found)) {
                only = found;
                ++count;
            }
        });
        return count == 1 ? only : ObjectHandle();
    }

    EffectComponent& Get(ObjectHandle effect) noexcept {
        return scene.world.Get<EffectComponent>(effect);
    }

    // effect가 기다리는 시스템을 다 읽은 것으로 한다.
    void Ready(ObjectHandle effect) noexcept {
        engine_plume_test::RuntimeSource source;
        source.AddUser(AmountName, PlumeTypeRegistry::Name(PlumeTypes::Float),
                       Span<const uint8>(reinterpret_cast<const uint8*>(&DefaultAmount),
                                         sizeof(DefaultAmount)));
        if (!Get(effect).ApplyLoadedSystem(system, source.Make())) {
            platform::Fatal("Test effect could not be made ready");
        }
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!scene.world.Frame()) {
                return false;
            }
        }

        return true;
    }

    // 쓰는 Subsystem만이다.
    Span<const WorldSubsystemType> Types() const noexcept {
        if (!options.hasPlume) {
            return {};
        }

        return Span<const WorldSubsystemType>(types, options.loads ? 2 : 1);
    }

    EffectCueOptions options;
    WorldSubsystemType types[2];
    CuePlayScene scene;
    AssetId system{};
    AssetId korean{};
    uint64 members[1] = {};
    ObjectHandle cue;
    // 쿠킹하기 전까지 고친다.
    EffectCueElement* element = nullptr;
    ObjectHandle actor;
    ObjectHandle component;
};

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return left.Equals(right, PlaceTolerance);
}

} // namespace

TEST(EffectCue_PlaysOnceWhereItHappened) {
    EffectCueScene test(List::Executed);
    REQUIRE(test.element->magnitudeVariable.TryAssign("Amount"));
    test.Open();
    AbilityCueParameters parameters;
    parameters.location = Vec3d(100.0, 20.0, 3.0);
    parameters.normalizedMagnitude = 0.25f;
    test.scene.Execute(test.component, Heavy, parameters);
    REQUIRE(test.Frame());

    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());
    const ObjectHandle owner = test.Get(effect).GetOwner();
    CHECK(owner != test.actor && test.Get(effect).autoDestroy);
    CHECK(test.Get(effect).GetSystem().asset == test.system);
    CHECK(IsNear(test.Get(effect).WorldLocation(), parameters.location.Value()));
    // 켜 달라고 해 두었으므로 시스템이 오면 켜진다. 크기는 첫 입자보다 먼저 들어간다.
    CHECK(!test.Get(effect).IsActive());
    test.Ready(effect);
    CHECK(test.Get(effect).IsActive());
    auto amount = test.Get(effect).GetFloat("Amount");
    CHECK(amount && amount.Value() == 0.25f);

    // 끝나면 스스로 사라진다.
    REQUIRE(test.Frames(1));
    REQUIRE(test.Get(effect).Instance() != nullptr);
    REQUIRE(test.Get(effect).Instance()->Users().SetInt(
        StateName, static_cast<int32>(PlumeExecutionState::Complete)));
    REQUIRE(test.Frames(CleanupFrames));
    CHECK(test.Effect().IsNull());
    CHECK(!test.scene.world.world->With<Actor>(owner, [](Actor&) noexcept {}));
}

// 범위를 벗어난 크기는 자르고, NaN은 0이다.
TEST(EffectCue_ClampsTheMagnitude) {
    struct Case {
        float sent;
        float expected;
    };

    const Case cases[] = {
        {3.0f, 1.0f}, {-2.0f, 0.0f}, {platform::PlatformMath::QuietNaN<float>(), 0.0f}};
    for (const Case& each : cases) {
        EffectCueScene test(List::Executed);
        REQUIRE(test.element->magnitudeVariable.TryAssign(AmountName));
        test.Open();
        AbilityCueParameters parameters;
        parameters.normalizedMagnitude = each.sent;
        test.scene.Execute(test.component, Heavy, parameters);
        REQUIRE(test.Frame());
        const ObjectHandle effect = test.Effect();
        REQUIRE(!effect.IsNull());
        test.Ready(effect);
        auto amount = test.Get(effect).GetFloat(AmountName);
        CHECK(amount && amount.Value() == each.expected);
    }
}

TEST(EffectCue_LeavesTheVariableAloneByDefault) {
    EffectCueScene test(List::Executed);
    test.Open();
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());
    test.Ready(effect);
    auto amount = test.Get(effect).GetFloat(AmountName);
    CHECK(amount && amount.Value() == DefaultAmount);
}

// 붙은 이펙트는 대상을 따라가되, 자리에서 정한 회전과 크기는 지킨다.
TEST(EffectCue_FollowsTheTarget) {
    EffectCueScene test(List::Loop);
    CuePlacement& placement = test.scene.assets.EditCue(test.cue).placement;
    placement.attach = CueAttach::Target;
    placement.overrideRotation = true;
    placement.rotation = Rotator<double>{0.0, 90.0, 0.0};
    placement.scale = Vec3d(2.0, 3.0, 4.0);
    const Quatd kept = placement.rotation.ToQuaternion();
    test.Open();
    const ObjectHandle root = test.scene.world.Get<Actor>(test.actor).RootComponent();
    REQUIRE(test.scene.world.Get<SceneComponent>(root).SetRelativeScale(Vec3d(5.0, 5.0, 5.0)));
    test.scene.MoveTo(test.actor, Vec3d(10.0, 0.0, 0.0));
    (void)test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());

    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());
    CHECK(test.Get(effect).GetOwner() == test.actor && test.Get(effect).Parent() == root);
    CHECK(IsNear(test.Get(effect).WorldLocation(), Vec3d(10.0, 0.0, 0.0)));
    CHECK(IsNear(test.Get(effect).WorldScale3D(), placement.scale));
    CHECK(test.Get(effect).WorldQuaternion().Equals(kept, PlaceTolerance));

    SceneComponent& target = test.scene.world.Get<SceneComponent>(root);
    REQUIRE(target.SetWorldLocationAndRotation(Vec3d(-7.0, 8.0, 9.0),
                                               Rotator<double>{0.0, 0.0, 45.0}.ToQuaternion()));
    REQUIRE(target.SetRelativeScale(Vec3d(0.5, 0.5, 0.5)));
    CHECK(IsNear(test.Get(effect).WorldLocation(), Vec3d(-7.0, 8.0, 9.0)));
    CHECK(IsNear(test.Get(effect).WorldScale3D(), placement.scale));
    CHECK(test.Get(effect).WorldQuaternion().Equals(kept, PlaceTolerance));
}

// 정하지 않은 회전과 크기는 대상을 따른다.
TEST(EffectCue_TurnsAndGrowsWithTheTarget) {
    EffectCueScene test(List::Loop);
    CuePlacement& placement = test.scene.assets.EditCue(test.cue).placement;
    placement.attach = CueAttach::Target;
    placement.overrideScale = false;
    test.Open();
    (void)test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());

    const Quatd turned = Rotator<double>{0.0, 60.0, 0.0}.ToQuaternion();
    SceneComponent& target = test.scene.world.Get<SceneComponent>(
        test.scene.world.Get<Actor>(test.actor).RootComponent());
    REQUIRE(target.SetRelativeRotation(turned) && target.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)));
    CHECK(IsNear(test.Get(effect).WorldScale3D(), Vec3d(2.0, 2.0, 2.0)));
    CHECK(test.Get(effect).WorldQuaternion().Equals(turned, PlaceTolerance));
}

TEST(EffectCue_StopsWithTheCue) {
    // 시스템을 기다리던 이펙트도, 돌던 이펙트도 남지 않는다.
    for (const bool isReady : {false, true}) {
        EffectCueScene test(List::Loop);
        test.Open();
        const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
        REQUIRE(test.Frame());
        const ObjectHandle effect = test.Effect();
        REQUIRE(!effect.IsNull());
        if (isReady) {
            test.Ready(effect);
        }

        REQUIRE(test.Frames(CleanupFrames));
        CHECK(test.Effect() == effect && test.Get(effect).IsActive() == isReady);
        test.scene.Remove(test.component, cue);
        REQUIRE(test.Frames(1));
        if (isReady) {
            // 새 입자만 멈춘다. 남은 입자가 없어지면 사라진다.
            CHECK(test.Effect() == effect);
            PlumeSystemInstance* const instance = test.Get(effect).Instance();
            REQUIRE(instance != nullptr);
            CHECK(instance->RequestedExecutionState() == PlumeExecutionState::Inactive);
            REQUIRE(instance->Users().SetInt(StateName,
                                             static_cast<int32>(PlumeExecutionState::Complete)));
        }

        REQUIRE(test.Frames(CleanupFrames));
        CHECK(test.Effect().IsNull());
    }
}

// 켜 둔 이펙트는 대상이 사라지면 꺼진다. World가 먼저 끝나도 된다.
TEST(EffectCue_StopsWhenTheTargetGoes) {
    EffectCueScene test(List::Loop);
    test.Open();
    (void)test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    REQUIRE(!test.Effect().IsNull());
    REQUIRE(test.scene.world.world->DestroyActor(test.actor));
    REQUIRE(test.Frames(1 + CleanupFrames));
    CHECK(test.Effect().IsNull());

    const ObjectHandle other = test.scene.world.Give(test.scene.SpawnAt({}));
    (void)test.scene.Start(other, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());
    test.Ready(effect);
    test.scene.world.End();
}

// 읽었지만 돌릴 수 없는 시스템의 이펙트는 남지 않는다.
TEST(EffectCue_LeavesNothingItCannotRun) {
    for (const List list : {List::Executed, List::Loop}) {
        EffectCueScene test(list, {.loads = true});
        test.Open();
        AbilityLogs logs;
        if (list == List::Loop) {
            (void)test.scene.Start(test.component, Heavy);
        } else {
            test.scene.Execute(test.component, Heavy);
        }

        REQUIRE(test.Frame());
        test.scene.Settle();
        REQUIRE(test.Frames(CleanupFrames));
        CHECK(test.Effect().IsNull());
        // 만들어 보기는 했다. Plume이 까닭을 남긴다.
        (void)logs.logs.Pump();
        CHECK(
            StringView(logs.sink.last).Contains("failed to load", StringComparison::CaseSensitive));
    }
}

// 크기가 0인 대상에도 낸다.
TEST(EffectCue_PlaysOnAFlatTarget) {
    EffectCueScene test(List::Loop);
    test.scene.assets.EditCue(test.cue).placement.attach = CueAttach::Target;
    test.Open();
    const ObjectHandle root = test.scene.world.Get<Actor>(test.actor).RootComponent();
    REQUIRE(test.scene.world.Get<SceneComponent>(root).SetRelativeScale(Vec3d(1.0, 1.0, 0.0)));
    (void)test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle effect = test.Effect();
    REQUIRE(!effect.IsNull());
    CHECK(test.Get(effect).Parent().IsNull());
}

// 크기를 물려받는 연출도 납작한 컴포넌트에 낸다. 뿌리는 멀쩡해도 크기가 0이라 붙지 않는다.
TEST(EffectCue_PlaysOnAFlatPart) {
    for (const bool keepsScale : {false, true}) {
        EffectCueScene test(List::Loop);
        CuePlacement& placement = test.scene.assets.EditCue(test.cue).placement;
        placement.attach = CueAttach::Target;
        placement.overrideScale = keepsScale;
        test.Open();
        World& world = *test.scene.world.world;
        const ObjectHandle root = test.scene.world.Get<Actor>(test.actor).RootComponent();
        const auto part = world.AddComponent<SceneComponent>(test.actor);
        REQUIRE(part);
        SceneComponent& flat = test.scene.world.Get<SceneComponent>(part.Value());
        REQUIRE(flat.AttachTo(root) && flat.SetRelativeScale(Vec3d(1.0, 1.0, 0.0)));
        AbilityCueParameters parameters;
        parameters.attachComponent = part.Value();
        (void)test.scene.Start(test.component, Heavy, parameters);
        REQUIRE(test.Frame());
        const ObjectHandle effect = test.Effect();
        REQUIRE(!effect.IsNull());
        CHECK(test.Get(effect).Parent() == (keepsScale ? root : ObjectHandle()));
    }
}

// 읽은 뒤 언어를 바꿔도 읽은 판을 낸다.
TEST(EffectCue_PlaysTheLoadedLanguage) {
    EffectCueScene test(List::Executed, {.isLocalized = true});
    test.Open();
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle first = test.Effect();
    REQUIRE(!first.IsNull());
    CHECK(test.Get(first).GetSystem().asset == test.korean);
    REQUIRE(test.scene.world.world->DestroyComponent(first) && test.Frames(CleanupFrames));

    test.Speak("en");
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    const ObjectHandle second = test.Effect();
    REQUIRE(!second.IsNull());
    CHECK(test.Get(second).GetSystem().asset == test.korean);
}

// 읽지 못한 시스템으로는 이펙트를 만들지 않는다. 켜지지도 사라지지도 않는 이펙트가 남기 때문이다.
TEST(EffectCue_NeedsItsSystem) {
    EffectCueScene test(List::Executed, {.inBundle = false});
    test.Open();
    AbilityLogs logs;
    test.scene.Execute(test.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(test.Effect().IsNull());
    CHECK(logs.Took(0, 1, "could not play executed 0: NotFound"));
}

TEST(EffectCue_IsQuietInAWorldWithoutEffects) {
    EffectCueScene test(List::Loop, {.hasPlume = false});
    test.Open();
    AbilityLogs logs;
    const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(test.Effect().IsNull());
    test.scene.Remove(test.component, cue);
    REQUIRE(test.Frames(1));
    CHECK(logs.Took(0));
}

} // namespace effect_cue_element_tests_file

} // namespace rocks::test
