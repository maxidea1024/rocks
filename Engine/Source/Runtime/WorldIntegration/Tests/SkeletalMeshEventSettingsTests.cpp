#include "AnimationCompositionComponentRig.h"

#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Core/Move.h>

// 처리기가 읽는 이벤트 설정의 시험이다(Docs/Design/AnimationComposition 8.8절, ACM12c).
namespace rocks::test {
namespace skeletal_mesh_event_settings_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using animation_fixture::AimEventSettings;
using mesh_fixture::ClipAsset;

constexpr float Strength = 0.375f;

// 처리기가 받은 것이다.
struct SettingsLog {
    uint32 withSettings = 0;
    uint32 without = 0;
    float strength = 0.0f;

    void Add(const SkeletalMeshClipEvent& event) noexcept {
        if (event.settings == nullptr) {
            ++without;
            return;
        }

        ++withSettings;
        const AimEventSettings* aim = event.settings->Get<AimEventSettings>();
        strength = aim != nullptr ? aim->strength : 0.0f;
    }
};

bool AddAim(Rig& rig, ClipEvent& event) noexcept {
    if (!event.settings.Emplace<AimEventSettings>(rig.fixture.types, rig.fixture.allocator)) {
        return false;
    }

    event.settings.Get<AimEventSettings>()->strength = Strength;
    return true;
}

bool RegisterSettings(Rig& rig) noexcept {
    return rig.ready &&
           generated::AnimationTestFixtures::RegisterModuleTypes(rig.fixture.modules).IsOk();
}

TEST(SkeletalMeshEventSettings_Composition) {
    Rig rig;
    REQUIRE(RegisterSettings(rig));
    const MutableComposition data = rig.Make();
    REQUIRE(data && rig.AddEvent(data, "plain", 0.125f, 0.0f, false) &&
            rig.AddEvent(data, "aim", 0.25f, 0.0f, false) && AddAim(rig, data->events[1]) &&
            rig.AddEvent(data, "combo", 0.375f, 0.0f, true) && AddAim(rig, data->events[2]) &&
            rig.Apply(Attack, data));
    SettingsLog log;
    REQUIRE(rig.With([&log](SkeletalMeshComponent& c) noexcept {
        return c.clipEvent
            .TryAddLambda([&log](WeakObjectRef<SkeletalMeshComponent>,
                                 const SkeletalMeshClipEvent& event) noexcept { log.Add(event); })
            .IsOk();
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(log.without == 1 && log.withSettings == 2 && log.strength == Strength);
}

// 단일 클립의 이벤트다. 앞 처리기가 컴포넌트의 클립을 놓게 해도 뒤 처리기가 받은 설정은 그 이벤트를
// 다 낼 때까지 유효하다.
TEST(SkeletalMeshEventSettings_SingleClip) {
    Rig rig;
    REQUIRE(RegisterSettings(rig));
    auto clip = mesh_fixture::MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton,
                                               rig.N("m0"), rig.N("step"), rig.N("swing"));
    REQUIRE(clip);
    // 아직 아무도 읽지 않는 새 사본이라 고쳐도 된다.
    REQUIRE(AddAim(rig, const_cast<AnimationClipShared&>(*clip).events[0]));
    SoftObjectRef<AnimationAsset> reference(rig.fixture.allocator);
    const SoftObjectRef<AnimationAsset> none(rig.fixture.allocator);
    REQUIRE(reference.TryAssign(ClipAsset, {}));
    SettingsLog log;
    bool cleared = false;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        SkeletalMeshComponent* mesh = &c;
        return c.clipEvent
                   .TryAddLambda([&, mesh](WeakObjectRef<SkeletalMeshComponent>,
                                           const SkeletalMeshClipEvent&) noexcept {
                       cleared = cleared ||
                                 (mesh->SetAnimation(none).IsOk() && mesh->LoadedClip() == nullptr);
                   })
                   .IsOk() &&
               c.clipEvent
                   .TryAddLambda(
                       [&log](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept { log.Add(event); })
                   .IsOk();
    }));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        if (!c.SetAnimationToPlay(reference)) {
            return false;
        }

        c.SetInitialPlaying(true);
        c.SetAnimationMode(AnimationMode::AnimationSingleNode);
        return c.ApplyLoadedClip(ClipAsset, clip).IsOk();
    }));
    // 컴포넌트가 마지막 사본을 갖게 한다.
    clip = {};
    REQUIRE(rig.Tick(0.4));
    CHECK(cleared && log.without == 0 && log.withSettings == 1 && log.strength == Strength);
}

} // namespace skeletal_mesh_event_settings_tests_file
} // namespace rocks::test
