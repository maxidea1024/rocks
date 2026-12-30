#include "CompositionDraftTestSupport.h"

#include <Animation/Skeleton.h>
#include <Animation/Tests/EventSettingsTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Object/TypeRegistry.h>

// 편집 초안이 이벤트의 설정을 지키는지 보는 시험이다(Docs/Design/AnimationComposition 8.8, 13.4절).
using namespace rocks;
namespace animation_event_settings_draft_tests_file {

#if ROCKS_WITH_EDITOR_DATA

using namespace rocks::composition_draft_test;
using namespace rocks::event_settings_test;

namespace {

// 0.25초와 0.5초의 이벤트를 가진 장면이다. 둘째에 설정이 있다.
struct SettingsScene {
    SettingsScene() noexcept : types(scene.allocator), modules(types, scene.allocator) {
        ready = scene.ready && RegisterAnimationTypes(modules).IsOk() &&
                RegisterSettings(modules) && scene.AddEvent(0.25f, 0.0f) &&
                scene.AddEvent(0.5f, 0.25f) &&
                AddAim(types, scene.allocator, scene.events[1], scene.N("Door"));
    }

    ~SettingsScene() {
        scene.events.Clear();
        CHECK(modules.Unregister().IsOk());
    }

    DraftScene scene;
    TypeRegistry types;
    ModuleRegistration modules;
    bool ready = false;
};

} // namespace

// 떠 온 값, 더한 값, 바꾼 값은 모두 사본이다. 지우고 옮겨도 설정은 자기 이벤트를 따라간다.
TEST(AnimationEventSettingsDraft_Edits) {
    SettingsScene rig;
    REQUIRE(rig.ready);
    const Name door = rig.scene.N("Door");
    AnimationEventDraft draft(rig.scene.allocator);
    REQUIRE(draft.Read(rig.scene.events.View(), {}) && draft.EnsureTracks(rig.scene.names));
    CHECK(draft.Events()[0].settings.IsEmpty() && HasAim(draft.Events()[1].settings, door));
    CHECK(draft.Events()[1].settings.Data() != rig.scene.events[1].settings.Data());

    // 붙여넣기: 자기 이벤트를 다시 더한다. 목록이 커지며 옮겨도 값이 맞다.
    for (uint32 at = 2; at < 12; ++at) {
        const auto added = draft.AddEvent(draft.Events()[1]);
        REQUIRE(added && added.Value() == at);
        CHECK(HasAim(draft.Events()[at].settings, door));
    }

    // 자기 이벤트로 바꾼다. 자기 자신이어도 된다.
    REQUIRE(draft.SetEvent(1, draft.Events()[1]) && draft.SetEvent(0, draft.Events()[1]));
    CHECK(HasAim(draft.Events()[0].settings, door) && HasAim(draft.Events()[1].settings, door));
    REQUIRE(draft.SetEvent(1, ClipEvent{}));
    CHECK(draft.Events()[1].settings.IsEmpty() && HasAim(draft.Events()[0].settings, door));

    const uint32 removed[] = {0, 3};
    REQUIRE(draft.RemoveEvents(Indices(removed)) && draft.Events().Size() == 10);
    CHECK(draft.Events()[0].settings.IsEmpty());
    for (uint32 at = 1; at < draft.Events().Size(); ++at) {
        CHECK(HasAim(draft.Events()[at].settings, door));
    }

    // 되돌리기: 원본을 다시 떠 오면 고치기 전의 값이다.
    REQUIRE(draft.Read(rig.scene.events.View(), {}));
    CHECK(draft.Events().Size() == 2 && draft.Events()[0].settings.IsEmpty() &&
          HasAim(draft.Events()[1].settings, door));
}

// 컴포지션의 초안은 고칠 때마다 상태를 복사한다. 설정은 그대로 남는다.
TEST(AnimationEventSettingsDraft_Composition) {
    SettingsScene rig;
    REQUIRE(rig.ready);
    AnimationCompositionDraft draft(rig.scene.allocator);
    const uint32 first[] = {0};
    REQUIRE(rig.scene.Read(draft) && draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0)) &&
            draft.MoveSegments(0, Indices(first), 0.25) && draft.Finish());
    const Span<const ClipEvent> events = draft.Events().Events();
    REQUIRE(events.Size() == 2);
    CHECK(events[0].settings.IsEmpty() && HasAim(events[1].settings, rig.scene.N("Door")));
}

// 설정을 복사하지 못하면 초안은 그대로다.
TEST(AnimationEventSettingsDraft_AllocationFailures) {
    SettingsScene rig;
    REQUIRE(rig.ready);
    const Name door = rig.scene.N("Door");
    test::NFailAllocator failing(rig.scene.allocator);
    AnimationEventDraft draft(failing);
    REQUIRE(draft.Read(rig.scene.events.View(), {}) && draft.EnsureTracks(rig.scene.names));
    // 값 블록, 문자열 차례로 실패시킨다.
    for (const uint32 attempt : {1u, 2u}) {
        failing.FailOnAttempt(attempt);
        CHECK(draft.SetEvent(0, rig.scene.events[1]).Error() == ErrorCode::OutOfMemory);
        failing.FailOnAttempt(attempt);
        CHECK(draft.AddEvent(rig.scene.events[1]).Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
        REQUIRE(draft.Events().Size() == 2);
        CHECK(draft.Events()[0].settings.IsEmpty() && draft.Events()[0].time == 0.25f &&
              HasAim(draft.Events()[1].settings, door));
    }

    REQUIRE(draft.SetEvent(0, rig.scene.events[1]));
    CHECK(HasAim(draft.Events()[0].settings, door));
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_event_settings_draft_tests_file
