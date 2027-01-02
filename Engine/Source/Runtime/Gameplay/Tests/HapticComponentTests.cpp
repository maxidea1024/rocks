#include "HapticComponentTestWorld.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <World/SceneComponent.generated.h>

// 월드의 진동 시험이다(Docs/Design/InputActions 10.3·10.4절, IA12b). 프레임은 0.25초다.
using namespace rocks;
namespace haptic_component_tests_file {

using namespace rocks::haptic_test;

namespace {

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= 1.0e-4f;
}

// 안쪽 반경 100, 바깥 1000인 구다.
ShapeAttenuationSettings Falloff(Allocator& allocator) noexcept {
    ShapeAttenuationSettings settings(allocator);
    settings.shapeExtents = Vec3(100.0f, 0.0f, 0.0f);
    settings.falloffDistance = 1000.0f;
    return settings;
}

} // namespace

// 가까우면 세고 멀면 약하다. 여럿이면 가장 센 값이다.
TEST(HapticComponent_DistanceAndMaximum) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle first = test.Add(0.0);
    const ObjectHandle second = test.Add(2000.0);
    for (const ObjectHandle component : {first, second}) {
        test.SetEffect(component, 0.8f, 100.0f);
        test.Change(component, [&](HapticComponent& haptic) noexcept {
            CHECK(haptic.AdjustAttenuation(Falloff(test.allocator)));
            CHECK(haptic.overrideAttenuation);
        });
        CHECK(test.Play(component) == ErrorCode::None);
    }

    CHECK(test.Player().Count() == 2);
    CHECK(Near(test.At(0.0), 0.8f));
    CHECK(Near(test.At(600.0), 0.4f));
    CHECK(Near(test.At(-5000.0), 0.0f));
    // 첫째에서 800, 둘째에서 1200 떨어진 자리다.
    CHECK(Near(test.At(800.0), 0.8f * 0.3f));
    CHECK(Near(test.At(1900.0), 0.8f));

    // 재생 중에 바꾼 세기와 자리, 감쇠를 바로 쓴다.
    test.Change(first, [](HapticComponent& haptic) noexcept {
        CHECK(haptic.SetIntensityMultiplier(0.5f));
        CHECK(haptic.SetRelativeLocation(Vec3d(-5000.0, 0.0, 0.0)));
    });
    CHECK(Near(test.At(-5000.0), 0.4f));
    test.Change(first, [](HapticComponent& haptic) noexcept {
        haptic.attenuationOverrides.falloffDistance = -1.0f;
    });
    CHECK(test.At(-5000.0) == 0.0f);
    // 감쇠를 끄면 거리와 상관없다.
    test.Change(first,
                [](HapticComponent& haptic) noexcept { haptic.overrideAttenuation = false; });
    CHECK(Near(test.At(1.0e6), 0.4f));
    test.Change(first,
                [](HapticComponent& haptic) noexcept { haptic.intensityMultiplier = -2.0f; });
    CHECK(test.At(1.0e6) == 0.0f);
}

// 한 번짜리는 길이를 넘은 프레임에 끝나고, 반복은 이어진다. 길이 0은 반복이어도 끝난다.
TEST(HapticComponent_EndsAndLoops) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    test.SetEffect(component, 0.5f, 0.5f);
    uint32 finished = 0;
    test.CountFinished(component, finished);
    CHECK(test.Play(component) == ErrorCode::None);
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(test.IsPlaying(component));
    CHECK(Near(test.At(0.0), 0.5f));
    REQUIRE(test.Tick());
    CHECK(!test.IsPlaying(component));
    CHECK(finished == 1);
    CHECK(test.At(0.0) == 0.0f);

    // 시작 시각이 길이를 넘으면 다음 프레임에 끝난다.
    CHECK(test.Play(component, 5.0f) == ErrorCode::None);
    REQUIRE(test.Tick());
    CHECK(finished == 2);

    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.looping = true; });
    CHECK(test.Play(component) == ErrorCode::None);
    for (uint32 frame = 0; frame < 9; ++frame) {
        REQUIRE(test.Tick());
    }

    CHECK(test.IsPlaying(component));
    // 재생 중에 반복을 끄면 끝난다.
    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.looping = false; });
    REQUIRE(test.Tick());
    CHECK(!test.IsPlaying(component));
    CHECK(finished == 3);

    test.SetEffect(component, 0.5f, 0.0f, 8);
    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.looping = true; });
    CHECK(test.Play(component) == ErrorCode::None);
    CHECK(Near(test.At(0.0), 0.5f));
    REQUIRE(test.Tick());
    CHECK(finished == 4);
}

// 일시정지 중에는 시각이 멈추고, 시간 배율은 고른 대로 듣는다.
TEST(HapticComponent_PauseAndTimeScale) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle scaled = test.Add();
    const ObjectHandle unscaled = test.Add();
    for (const ObjectHandle component : {scaled, unscaled}) {
        test.SetEffect(component, 0.5f, 0.6f);
        CHECK(test.Play(component) == ErrorCode::None);
    }

    test.Change(unscaled,
                [](HapticComponent& haptic) noexcept { haptic.ignoreTimeDilation = true; });
    test.world->SetPaused(true);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(test.Tick());
    }

    CHECK(test.IsPlaying(scaled) && test.IsPlaying(unscaled));
    test.world->SetPaused(false);
    REQUIRE(test.world->Clock().SetTimeScale(0.5));
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    // 배율을 따르면 0.375초, 무시하면 0.75초 지났다.
    CHECK(test.IsPlaying(scaled));
    CHECK(!test.IsPlaying(unscaled));
}

// 잘못된 값은 아무것도 바꾸지 않는다.
TEST(HapticComponent_RejectsInvalidValues) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    CHECK(test.Play(component) == ErrorCode::InvalidArgument);
    test.SetEffect(component, 0.5f, 1.0f);
    const float notFinite = platform::PlatformMath::Infinity<float>();
    CHECK(test.Play(component, -1.0f) == ErrorCode::InvalidArgument);
    CHECK(test.Play(component, notFinite) == ErrorCode::InvalidArgument);
    test.Change(component, [&](HapticComponent& haptic) noexcept {
        CHECK(haptic.SetIntensityMultiplier(-1.0f).Error() == ErrorCode::InvalidArgument);
        CHECK(haptic.SetIntensityMultiplier(notFinite).Error() == ErrorCode::InvalidArgument);
        CHECK(haptic.intensityMultiplier == 1.0f);
        ShapeAttenuationSettings bad = Falloff(test.allocator);
        bad.falloffDistance = -1.0f;
        CHECK(haptic.AdjustAttenuation(bad).Error() == ErrorCode::InvalidArgument);
        CHECK(!haptic.overrideAttenuation);

        input::HapticEffect effect(test.allocator);
        CHECK(haptic.SetEffect(effect).Error() == ErrorCode::InvalidArgument);
        REQUIRE(FillEffect(effect, 9, 1.0f, 1.0f));
        effect.channels[0].curveAsset = 0;
        CHECK(haptic.SetEffect(effect).Error() == ErrorCode::InvalidArgument);
        haptic.overrideAttenuation = true;
        haptic.attenuationOverrides.coneOffset = -1.0f;
        CHECK(haptic.Play().Error() == ErrorCode::InvalidArgument);
        haptic.overrideAttenuation = false;
    });
    CHECK(!test.IsPlaying(component));
    CHECK(test.Play(component) == ErrorCode::None);
    CHECK(Near(test.At(0.0), 0.5f));
}

// 다시 재생하면 앞의 것을 알리고 처음부터 낸다. 멈추면 한 번 알린다.
TEST(HapticComponent_RestartAndStop) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.autoDestroy = true; });
    test.SetEffect(component, 0.5f, 0.6f);
    uint32 finished = 0;
    test.CountFinished(component, finished);
    CHECK(test.Play(component) == ErrorCode::None);
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(test.Play(component) == ErrorCode::None);
    CHECK(finished == 1);
    CHECK(test.Player().Count() == 1);
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(test.IsPlaying(component));

    // 재생 중에 효과를 바꾸면 처음부터 다시 한다. autoDestroy는 보지 않는다.
    test.SetEffect(component, 0.25f, 0.6f, 8);
    CHECK(finished == 2);
    CHECK(test.IsPlaying(component));
    CHECK(Near(test.At(0.0), 0.25f));

    test.Change(component, [](HapticComponent& haptic) noexcept {
        haptic.Stop();
        haptic.Stop();
    });
    CHECK(finished == 3);
    CHECK(test.Player().Count() == 0);
    REQUIRE(test.Tick());
    CHECK(!test.world->GetComponentState(component));
}

// 끝남 알림 안에서 다시 재생하거나 파괴한다.
TEST(HapticComponent_PlaysAndDestroysInsideNotification) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle first = test.Add();
    const ObjectHandle second = test.Add();
    const ObjectHandle third = test.Add();
    uint32 finished[3] = {};
    const ObjectHandle components[] = {first, second, third};
    for (uint32 index = 0; index < 3; ++index) {
        test.SetEffect(components[index], 0.5f, 0.1f);
        test.Change(components[index],
                    [](HapticComponent& haptic) noexcept { haptic.autoDestroy = true; });
        test.CountFinished(components[index], finished[index]);
    }

    // 첫째가 끝나면 같은 프레임에 끝난 둘째를 다시 재생하고 셋째를 파괴한다. 자신도 한 번 더 낸다.
    struct Reaction {
        HapticWorld* test;
        ObjectHandle first;
        ObjectHandle second;
        ObjectHandle third;
        bool done = false;
    } reaction{&test, first, second, third};
    test.Change(first, [&reaction](HapticComponent& haptic) noexcept {
        CHECK(haptic.playbackFinished.TryAddLambda([&reaction]() noexcept {
            if (reaction.done) {
                return;
            }

            reaction.done = true;
            CHECK(reaction.test->Play(reaction.second) == ErrorCode::None);
            CHECK(reaction.test->world->DestroyComponent(reaction.third));
            CHECK(reaction.test->Play(reaction.first) == ErrorCode::None);
        }));
    });
    for (const ObjectHandle component : components) {
        CHECK(test.Play(component) == ErrorCode::None);
    }

    REQUIRE(test.Tick());
    CHECK(finished[0] == 1);
    // 밀린 끝남은 다시 재생할 때 한 번 왔고, 새 재생을 파괴하지 않는다.
    CHECK(finished[1] == 1);
    CHECK(finished[2] == 0);
    CHECK(test.IsPlaying(first) && test.IsPlaying(second));
    CHECK(test.Player().Count() == 2);
    REQUIRE(test.Tick());
    CHECK(finished[0] == 2 && finished[1] == 2);
    REQUIRE(test.Tick());
    CHECK(!test.world->GetComponentState(first) && !test.world->GetComponentState(second));
}

// 컴포넌트가 사라질 때: 한 번짜리는 그 자리에서 끝까지, 반복과 stopWhenOwnerDestroyed는 멈춘다.
// 알림은 없다.
TEST(HapticComponent_LeavesOneShotWhenDestroyed) {
    HapticWorld test;
    REQUIRE(test.ready);
    uint32 finished = 0;
    const ObjectHandle shot = test.Add(0.0);
    const ObjectHandle loop = test.Add(50000.0);
    const ObjectHandle owned = test.Add(-50000.0);
    for (const ObjectHandle component : {shot, loop, owned}) {
        test.SetEffect(component, 0.8f, 1.0f);
        test.CountFinished(component, finished);
        test.Change(component, [&](HapticComponent& haptic) noexcept {
            CHECK(haptic.AdjustAttenuation(Falloff(test.allocator)));
        });
    }

    test.Change(loop, [](HapticComponent& haptic) noexcept { haptic.looping = true; });
    test.Change(owned,
                [](HapticComponent& haptic) noexcept { haptic.stopWhenOwnerDestroyed = true; });
    for (const ObjectHandle component : {shot, loop, owned}) {
        CHECK(test.Play(component) == ErrorCode::None);
    }

    REQUIRE(test.Tick());
    CHECK(test.Player().Count() == 3);
    for (const ObjectHandle component : {shot, loop, owned}) {
        CHECK(test.world->DestroyActor(test.world->GetOwningActor(component)));
    }

    REQUIRE(test.Tick());
    CHECK(test.Player().Count() == 1);
    CHECK(Near(test.At(0.0), 0.8f));
    CHECK(Near(test.At(600.0), 0.4f));
    CHECK(test.At(50000.0) == 0.0f);
    CHECK(test.At(-50000.0) == 0.0f);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(test.Tick());
    }

    CHECK(test.Player().Count() == 0);
    CHECK(finished == 0);
}

// 재생성으로 끝난 컴포넌트의 진동은 남지 않는다.
TEST(HapticComponent_RegenerationDropsPlayback) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    test.SetEffect(component, 0.5f, 10.0f);
    uint32 finished = 0;
    test.CountFinished(component, finished);
    CHECK(test.Play(component) == ErrorCode::None);
    CHECK(test.Player().Count() == 1);
    const ObjectHandle ended[] = {component};
    REQUIRE(test.world->EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    CHECK(test.Player().Count() == 0);
    CHECK(finished == 0);
}

// 끄면 멈추고, stopOnDisable을 끄면 이어진다. 게임이 끝나면 목록이 빈다.
TEST(HapticComponent_DisableAndEndPlay) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle stops = test.Add();
    const ObjectHandle stays = test.Add();
    uint32 finished = 0;
    test.CountFinished(stops, finished);
    test.CountFinished(stays, finished);
    test.Change(stays, [](HapticComponent& haptic) noexcept { haptic.stopOnDisable = false; });
    for (const ObjectHandle component : {stops, stays}) {
        test.SetEffect(component, 0.5f, 10.0f);
        CHECK(test.Play(component) == ErrorCode::None);
        test.Change(component,
                    [](HapticComponent& haptic) noexcept { CHECK(haptic.SetEnabled(false)); });
    }

    REQUIRE(test.Tick());
    CHECK(!test.IsPlaying(stops) && test.IsPlaying(stays));
    CHECK(finished == 1);
    REQUIRE(test.world->EndPlay(EndPlayReason::Quit));
    CHECK(test.Player().Count() == 0);
    CHECK(finished == 1);
}

// 로드가 끝나야 시작하고, autoActivate는 그때 재생한다. 같은 에셋은 사본 하나를 나눈다.
TEST(HapticComponent_LoadsAssetsBeforePlaying) {
    HapticWorld test;
    REQUIRE(test.ready);
    test.scene.worker.hold = true;
    const ObjectHandle waiting = test.Add();
    const ObjectHandle automatic = test.Add();
    test.Change(automatic, [](HapticComponent& haptic) noexcept { haptic.autoActivate = true; });
    for (const ObjectHandle component : {waiting, automatic}) {
        REQUIRE(test.AssignEffect(component, EffectNumber));
        REQUIRE(test.AssignAttenuation(component, AttenuationNumber));
    }

    CHECK(test.Play(waiting, 0.5f) == ErrorCode::None);
    CHECK(test.Play(waiting, 0.25f) == ErrorCode::None);
    CHECK(test.IsPlaying(waiting));
    CHECK(test.Player().Count() == 0);
    REQUIRE(test.Tick());
    CHECK(!test.IsPlaying(automatic));

    REQUIRE(test.Settle());
    CHECK(test.Player().Count() == 1);
    CHECK(test.world->GetSubsystem<ComponentAssetLoader>()->Stats().sharedValues == 2);
    REQUIRE(test.Tick());
    CHECK(test.Player().Count() == 2);
    CHECK(Near(test.At(0.0), 0.5f));
    CHECK(Near(test.At(600.0), 0.25f));
    // waiting은 0.25초부터 시작했으므로 먼저 끝난다.
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(!test.IsPlaying(waiting));
}

// 읽지 못한 에셋으로는 재생하지 않는다. autoDestroy는 시작하지 못한 재생도 거둔다.
TEST(HapticComponent_FailedLoadDoesNotPlay) {
    HapticWorld test;
    REQUIRE(test.ready);
    const ObjectHandle missing = test.Add();
    CHECK(test.AssignEffect(missing, MissingNumber));
    CHECK(test.Play(missing) == ErrorCode::NotReady);

    // 감쇠 값이 잘못됐다: 감쇠 없이 월드 어디서나 떨지 않게 한다.
    const ObjectHandle bad = test.Add();
    test.Change(bad, [](HapticComponent& haptic) noexcept { haptic.autoDestroy = true; });
    test.SetEffect(bad, 0.5f, 10.0f);
    uint32 finished = 0;
    test.CountFinished(bad, finished);
    REQUIRE(test.AssignAttenuation(bad, BadAttenuationNumber));
    CHECK(test.Play(bad) == ErrorCode::None);
    REQUIRE(test.Settle());
    CHECK(test.Player().Count() == 0);
    CHECK(finished == 0);
    REQUIRE(test.Tick());
    CHECK(!test.world->GetComponentState(bad));

    // 재생 중에 바꾼 감쇠를 읽지 못하면 멈춘다. 직접 값을 쓰면 상관없다.
    const ObjectHandle stops = test.Add();
    const ObjectHandle stays = test.Add();
    for (const ObjectHandle component : {stops, stays}) {
        test.SetEffect(component, 0.5f, 10.0f);
        CHECK(test.Play(component) == ErrorCode::None);
    }

    test.Change(stays, [&](HapticComponent& haptic) noexcept {
        CHECK(haptic.AdjustAttenuation(Falloff(test.allocator)));
    });
    REQUIRE(test.AssignAttenuation(stops, BadAttenuationNumber));
    REQUIRE(test.AssignAttenuation(stays, BadAttenuationNumber));
    REQUIRE(test.Settle());
    CHECK(!test.IsPlaying(stops));
    CHECK(test.IsPlaying(stays));
}

// 로드를 기다리는 재생을 멈추면 알림이 없고, autoDestroy는 본다.
TEST(HapticComponent_StopsWhileLoading) {
    HapticWorld test;
    REQUIRE(test.ready);
    test.scene.worker.hold = true;
    const ObjectHandle component = test.Add();
    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.autoDestroy = true; });
    uint32 finished = 0;
    test.CountFinished(component, finished);
    REQUIRE(test.AssignEffect(component, EffectNumber));
    CHECK(test.Play(component) == ErrorCode::None);
    test.Change(component, [](HapticComponent& haptic) noexcept { haptic.Stop(); });
    CHECK(finished == 0);
    REQUIRE(test.Settle());
    CHECK(test.Player().Count() == 0);
    REQUIRE(test.Tick());
    CHECK(!test.world->GetComponentState(component));
}

// 에셋을 다시 저장하면 재생 중인 진동도 새 효과를 쓴다.
TEST(HapticComponent_FollowsNewAssetVersion) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene newVersion(env);
    REQUIRE((newVersion.Ready() && AddAssets(newVersion, 0.25f) && newVersion.Start()));
    {
        HapticWorld test(WorldKind::Game, true);
        REQUIRE(test.ready);
        const ObjectHandle component = test.Add();
        REQUIRE(test.AssignEffect(component, EffectNumber));
        REQUIRE(test.Settle());
        CHECK(test.Play(component) == ErrorCode::None);
        CHECK(Near(test.At(0.0), AssetLevel));

        REQUIRE(test.scene.Save(newVersion, EffectNumber));
        test.world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
        REQUIRE(test.Settle());
        CHECK(test.IsPlaying(component));
        CHECK(Near(test.At(0.0), 0.25f));
    }

    CHECK(newVersion.manager->Shutdown());
}

// 컴포넌트 없이 한 자리에서 낸다. 번호로 멈춘다.
TEST(WorldHaptic_PlaysAtPlace) {
    HapticWorld test;
    REQUIRE(test.ready);
    auto& gameplay = *test.world->GetSubsystem<GameplayWorldSubsystem>();
    input::HapticEffect effect(test.allocator);
    REQUIRE(FillEffect(effect, 7, 0.8f, 0.3f));
    ShapeAttenuationSettings falloff = Falloff(test.allocator);
    Transform place;
    place.translation = Vec3d(500.0, 0.0, 0.0);
    const auto once =
        gameplay.PlayHapticAt(effect, place, {.intensity = 0.5f, .attenuation = &falloff});
    REQUIRE(once);
    // 넘긴 값을 바꿔도 재생 중인 것은 그대로다.
    falloff.falloffDistance = 1.0f;
    effect.channels.Clear();
    CHECK(Near(test.At(500.0), 0.4f));
    CHECK(Near(test.At(1100.0), 0.2f));
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(test.Player().Count() == 0);
    CHECK(!gameplay.StopWorldHaptic(once.Value()));

    REQUIRE(FillEffect(effect, 7, 0.8f, 0.3f));
    const auto looped = gameplay.PlayHapticAt(effect, place, {.looping = true});
    REQUIRE(looped);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(test.Tick());
    }

    CHECK(Near(test.At(-9000.0), 0.8f));
    CHECK(gameplay.StopWorldHaptic(looped.Value()));
    CHECK(test.Player().Count() == 0);

    falloff.falloffDistance = -1.0f;
    CHECK(gameplay.PlayHapticAt(effect, place, {.attenuation = &falloff}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(gameplay.PlayHapticAt(effect, place, {.intensity = -1.0f}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(gameplay.PlayHapticAt(effect, place, {.startTime = -1.0f}).Error() ==
          ErrorCode::InvalidArgument);
    effect.id = Guid{};
    CHECK(gameplay.PlayHapticAt(effect, place).Error() == ErrorCode::InvalidArgument);
    CHECK(test.Player().Count() == 0);
}

// 붙인 것은 대상을 따라가고, 끝나면 컴포넌트가 사라진다.
TEST(WorldHaptic_FollowsWhatItIsAttachedTo) {
    HapticWorld test;
    REQUIRE(test.ready);
    auto& gameplay = *test.world->GetSubsystem<GameplayWorldSubsystem>();
    const auto actor = test.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const auto root = test.world->AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    input::HapticEffect effect(test.allocator);
    REQUIRE(FillEffect(effect, 7, 0.8f, 0.3f));
    const ShapeAttenuationSettings falloff = Falloff(test.allocator);
    HapticAttachOptions options;
    options.place = Transform{};
    options.place.Value().translation = Vec3d(100.0, 0.0, 0.0);
    options.playback.attenuation = &falloff;
    const auto spawned = gameplay.SpawnHapticAttached(root.Value(), effect, options);
    REQUIRE(spawned);
    CHECK(Near(test.At(100.0), 0.8f));
    CHECK(test.world->With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(5000.0, 0.0, 0.0)));
    }));
    CHECK(Near(test.At(5100.0), 0.8f));
    CHECK(test.At(100.0) == 0.0f);
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    REQUIRE(test.Tick());
    CHECK(test.Player().Count() == 0);
    CHECK(!test.world->GetComponentState(spawned.Value()));

    // 실패하면 아무것도 남지 않는다.
    CHECK(gameplay.SpawnHapticAttached(actor.Value(), effect).Error() ==
          ErrorCode::InvalidArgument);
    options.playback.intensity = -1.0f;
    CHECK(gameplay.SpawnHapticAttached(root.Value(), effect, options).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(test.Player().Count() == 0);
}

// 편집 World에서는 재생하지 않고, 감쇠만 읽는다.
TEST(HapticComponent_EditorWorldOnlyReadsAttenuation) {
    HapticWorld test(WorldKind::Editor);
    REQUIRE(test.ready);
    const ObjectHandle component = test.Add();
    REQUIRE(test.AssignEffect(component, EffectNumber));
    REQUIRE(test.AssignAttenuation(component, AttenuationNumber));
    REQUIRE(test.Settle());
    CHECK(test.world->GetSubsystem<ComponentAssetLoader>()->Stats().held == 1);
    CHECK(test.Play(component) == ErrorCode::NotReady);
    CHECK(!test.IsPlaying(component));
}

} // namespace haptic_component_tests_file
