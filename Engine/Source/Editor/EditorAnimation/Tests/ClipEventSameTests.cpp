#include "../Private/ClipEventSame.h"

#include "../Private/AssetSources.h"
#include "AnimationEditsTestSupport.h"
#include "SwitchedAllocator.h"

#include <Animation/ClipSource.h>
#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Platform/PlatformMath.h>

// 이벤트 비교와 에셋의 변경 표지의 시험이다(Docs/Design/AnimationComposition 13.14.3절).
namespace rocks::editor::clip_event_same_tests {

using namespace animation_edits_test_support;
using animation_fixture::AimEventSettings;

struct EventScene : AssetEditsScene {
    EventScene() noexcept : AssetEditsScene("event-same", "event-same-engine") {
        ready = areClipsReady &&
                generated::AnimationTestFixtures::RegisterModuleTypes(env.modules).IsOk();
    }

    Optional<ContentHash> Hash(const ClipEvent& event) noexcept {
        return HashClipEvent(Packages(), event, env.allocator);
    }

    // 해시도 같은 답이어야 한다.
    bool Same(const ClipEvent& a, const ClipEvent& b) noexcept {
        const bool isSame = IsSameClipEvent(Packages(), a, b, env.allocator);
        const auto hash = Hash(a);
        CHECK(hash && (hash == Hash(b)) == isSame);
        return isSame;
    }

    // 기본 이벤트를 fn으로 고친 것이 처음 것과 다른지다.
    template <class Fn>
    bool Differs(Fn&& fn) noexcept {
        ClipEvent before;
        ClipEvent after;
        fn(after);
        return !Same(before, after) && !Same(after, before) && Same(after, after);
    }

    bool SetAim(ClipEvent& event, float strength, StringView note) noexcept {
        if (!event.settings.Emplace<AimEventSettings>(env.types, env.allocator)) {
            return false;
        }

        AimEventSettings& aim = *event.settings.Get<AimEventSettings>();
        aim.strength = strength;
        return aim.note.TryAssign(note).IsOk();
    }

    bool ready = false;
};

TEST(EditorAnimation_ClipEventSame) {
    EventScene scene;
    REQUIRE(scene.ready);
    // 필드를 더하면 IsSameClipEvent와 HashClipEvent와 아래의 비교에도 더한다. 빠지면 그 필드만 바꾼
    // 편집이 사라진다.
    CHECK(GeneratedType<ClipEvent>::Schema().fields.Size() == 15);
    const auto name = scene.env.names.TryIntern("Hit");
    REQUIRE(name);
    CHECK(scene.Same(ClipEvent{}, ClipEvent{}));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.time = 1.0f; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.duration = 1.0f; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.track = 1; }));
    CHECK(scene.Differs([&](ClipEvent& event) noexcept { event.name = name.Value(); }));
    CHECK(scene.Differs([&](ClipEvent& event) noexcept { event.type = name.Value(); }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.triggerChance = 0.5f; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.triggerOnDedicatedServer = false; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.triggerOnFollower = true; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.triggerWeightThreshold = 0.5f; }));
    CHECK(scene.Differs(
        [](ClipEvent& event) noexcept { event.filterType = ClipEventFilterType::Lod; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.filterLod = 2; }));
    CHECK(scene.Differs([](ClipEvent& event) noexcept { event.immediate = true; }));
    CHECK(scene.Differs(
        [](ClipEvent& event) noexcept { event.linkMethod = AnimationLinkMethod::Proportional; }));
    CHECK(scene.Differs([&](ClipEvent& event) noexcept { event.linkSlot = name.Value(); }));
    // NaN도 비트가 같으면 같은 값이다.
    ClipEvent broken;
    broken.time = platform::PlatformMath::QuietNaN<float>();
    CHECK(scene.Same(broken, broken));
}

TEST(EditorAnimation_ClipEventSameComparesSettings) {
    EventScene scene;
    REQUIRE(scene.ready);
    ClipEvent plain;
    ClipEvent left;
    ClipEvent right;
    REQUIRE(scene.SetAim(left, 0.5f, "door") && scene.SetAim(right, 0.5f, "door"));
    CHECK(scene.Same(left, right) && !scene.Same(left, plain) && !scene.Same(plain, left));
    right.settings.Get<AimEventSettings>()->strength = 0.75f;
    CHECK(!scene.Same(left, right));
    REQUIRE(scene.SetAim(right, 0.5f, "window"));
    CHECK(!scene.Same(left, right));

    // 깊은 사본은 같다.
    Array<ClipEvent> copies(scene.env.allocator);
    REQUIRE(CopyClipEvents(Span<const ClipEvent>(&left, 1), copies) && copies.Size() == 1);
    CHECK(scene.Same(left, copies[0]));

    // 설정을 바이트로 만들지 못하면 모른다. 설정이 없으면 할당하지 않는다.
    SwitchedAllocator allocator(scene.env.allocator);
    allocator.fails = true;
    CHECK(!HashClipEvent(scene.Packages(), left, allocator));
    CHECK(HashClipEvent(scene.Packages(), plain, allocator) == scene.Hash(plain));
}

TEST(EditorAnimation_AssetSourcesSeeChanges) {
    EventScene scene;
    REQUIRE(scene.ready);
    AssetSources sources(scene.env.allocator);
    EditorPackageSet& packages = scene.Packages();
    // 적은 것이 없으면 읽은 적이 없는 것이다.
    CHECK(sources.HaveChanged(packages));
    REQUIRE(sources.Add(packages, {}));
    CHECK(sources.HaveChanged(packages));
    REQUIRE(sources.Add(packages, scene.Asset(WalkId)) &&
            sources.Add(packages, scene.Asset(RunId)));
    CHECK(!sources.HaveChanged(packages));
    const auto touch = [](AnimationClip& clip) noexcept {
        clip.rateScale = 2.0f;
        return true;
    };
    REQUIRE(scene.Change<AnimationClip>(scene.Asset(JogId), touch));
    CHECK(!sources.HaveChanged(packages));
    REQUIRE(scene.Change<AnimationClip>(scene.Asset(RunId), touch));
    CHECK(sources.HaveChanged(packages));
    sources.Clear();
    REQUIRE(sources.Add(packages, scene.Asset(RunId)));
    CHECK(!sources.HaveChanged(packages));
}

} // namespace rocks::editor::clip_event_same_tests
