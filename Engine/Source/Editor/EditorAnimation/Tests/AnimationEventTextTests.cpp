#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/AnimationNameSearch.h"
#include "../Private/Events/AnimationEventText.h"
#include "AnimationCompositionEditsTestBench.h"

#include <Animation/ClipSource.h>
#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 복사한 이벤트의 글과 이름을 모으는 것의 시험이다(Docs/Design/AnimationComposition
// 13.16.7·13.16.11절).
namespace animation_event_text_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_edits_test_support;
using animation_fixture::AimEventSettings;

struct TextBench : CompositionBench {
    TextBench() noexcept {
        ready = ready && generated::AnimationTestFixtures::RegisterModuleTypes(env.modules).IsOk();
    }

    Result<void> Read(StringView text) noexcept {
        return ReadAnimationEventText(Packages(), text, copied);
    }

    // event를 쓴 결과다.
    Result<void> Write(ClipEvent&& event) noexcept {
        AnimationCopiedEvents written(env.allocator);
        written.source = FixedId(CompositionId);
        text.Clear();
        auto added = written.events.TryPushBack(Move(event));
        return added ? WriteAnimationEventText(Packages(), written, text) : Move(added);
    }

    StringBuilder<> text{env.allocator};
    AnimationCopiedEvents copied{env.allocator};
};

TEST(EditorAnimation_EventTextKeepsEveryValue) {
    TextBench bench;
    REQUIRE(bench.ready);
    ClipEvent event;
    event.name = bench.N("Hit");
    event.type = bench.N("Trail");
    event.time = 1.1f;
    event.duration = 0.3f;
    event.track = 4;
    event.triggerChance = 0.25f;
    event.triggerOnDedicatedServer = false;
    event.triggerOnFollower = true;
    event.triggerWeightThreshold = 0.125f;
    event.filterType = ClipEventFilterType::Lod;
    event.filterLod = 2;
    event.immediate = true;
    event.linkMethod = AnimationLinkMethod::Proportional;
    event.linkSlot = bench.N("UpperBody");
    REQUIRE(event.settings.Emplace<AimEventSettings>(bench.env.types, bench.env.allocator));
    event.settings.Get<AimEventSettings>()->strength = 0.75f;
    event.settings.Get<AimEventSettings>()->target = bench.N("Head");
    REQUIRE(bench.Write(Move(event)));
    CHECK(IsAnimationEventText(bench.text.View()));

    REQUIRE(bench.Read(bench.text.View()) && bench.copied.events.Size() == 1);
    CHECK(bench.copied.source == FixedId(CompositionId));
    const ClipEvent& read = bench.copied.events[0];
    CHECK(read.name == bench.N("Hit") && read.type == bench.N("Trail"));
    CHECK(read.time == 1.1f && read.duration == 0.3f && read.track == 4);
    CHECK(read.triggerChance == 0.25f && !read.triggerOnDedicatedServer && read.triggerOnFollower);
    CHECK(read.triggerWeightThreshold == 0.125f && read.filterType == ClipEventFilterType::Lod &&
          read.filterLod == 2);
    CHECK(read.immediate && read.linkMethod == AnimationLinkMethod::Proportional &&
          read.linkSlot == bench.N("UpperBody"));
    const AimEventSettings* const aim = read.settings.Get<AimEventSettings>();
    REQUIRE(aim != nullptr);
    CHECK(aim->strength == 0.75f && aim->target == bench.N("Head"));
}

TEST(EditorAnimation_EventTextRefusesBadValues) {
    TextBench bench;
    REQUIRE(bench.ready);
    AnimationCopiedEvents none(bench.env.allocator);
    CHECK(WriteAnimationEventText(bench.Packages(), none, bench.text).Error() ==
          ErrorCode::InvalidArgument);
    ClipEvent early;
    early.time = -1.0f;
    CHECK(bench.Write(Move(early)).Error() == ErrorCode::InvalidArgument);
    ClipEvent broken;
    broken.duration = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    CHECK(bench.Write(Move(broken)).Error() == ErrorCode::InvalidArgument);

    const auto fails = [&](StringView text, ErrorCode error) noexcept {
        const auto read = bench.Read(text);
        return !read && read.Error() == error && bench.copied.events.IsEmpty() &&
               bench.copied.source.IsNull();
    };
    CHECK(fails("", ErrorCode::CorruptData) && fails("Hit", ErrorCode::CorruptData));
    CHECK(fails("{\"rocksAnimationEvents\":2}", ErrorCode::Unsupported));
    CHECK(fails("{\"rocksAnimationEvents\":\"1\"}", ErrorCode::CorruptData));
    CHECK(fails("{\"rocksAnimationEvents\":1}", ErrorCode::CorruptData));

    // 하나라도 읽지 못하면 아무것도 주지 않는다.
    ClipEvent good;
    good.name = bench.N("Hit");
    REQUIRE(bench.Write(Move(good)));
    const StringView whole = bench.text.View();
    CHECK(fails(StringView(whole.Data(), whole.ByteCount() - 2), ErrorCode::CorruptData));
    StringBuilder<> damaged(bench.env.allocator);
    // 마지막 "]}" 앞에 모르는 필드의 이벤트를 넣는다.
    damaged.Append(StringView(whole.Data(), whole.ByteCount() - 2));
    damaged.Append(",{\"noSuchField\":1}]}");
    CHECK(fails(damaged.View(), ErrorCode::CorruptData));
}

// ---- 이름 ----

TEST(EditorAnimation_AnimationNamesFromOtherAssets) {
    TextBench bench;
    REQUIRE(bench.ready);
    // 저장하고 닫은 클립은 색인의 태그로, 열린 것은 저장하지 않은 값까지 읽는다.
    const auto add = [&](AnimationClip& clip, StringView name) noexcept {
        ClipEvent event;
        event.name = bench.N(name);
        return clip.events.TryPushBack(Move(event)).IsOk();
    };
    REQUIRE(bench.MakeClip("/Game/Roll", ExtraId, SkeletonId, [&](AnimationClip& clip) noexcept {
        return add(clip, "Roll") && add(clip, "hit");
    }));
    REQUIRE(bench.MakeClip("/Game/Trot", ExtraId + 1, OtherSkeletonId,
                           [&](AnimationClip& clip) noexcept { return add(clip, "Hoof"); }));
    REQUIRE(bench.Packages().Close(FixedId(ExtraId)));
    REQUIRE(bench.Change<AnimationClip>(
        bench.Asset(WalkId), [&](AnimationClip& clip) noexcept { return add(clip, "Step"); }));

    const auto collected = [&](ObjectHandle skeleton, StringView expected) noexcept {
        Array<String> names(bench.env.allocator);
        const Name own[] = {bench.N("Swing"), Name{}};
        StringBuilder<> joined(bench.env.allocator);
        if (!AddAnimationNames(bench.env.names, Span<const Name>(own, 2), names) ||
            !CollectAnimationNames(bench.Packages(), skeleton, AnimationNameKind::Notify, names)) {
            return false;
        }

        for (const String& name : names) {
            joined.Append(joined.View().IsEmpty() ? StringView() : StringView(","));
            joined.Append(name.View());
        }

        return EqualsIgnoringAsciiCase(joined.View(), expected);
    };
    // 대소문자만 다른 Hit와 hit는 하나다. 스켈레톤이 다른 Hoof는 없다.
    CHECK(collected(bench.Asset(SkeletonId), "Hit,Roll,Step,Swing"));
    CHECK(collected(bench.Asset(OtherSkeletonId), "Hoof,Swing"));
    CHECK(collected(ObjectHandle{}, "Swing"));
}

} // namespace animation_event_text_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
