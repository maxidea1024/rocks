#include "InspectorNoticeWindow.h"
#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

// 되돌리기 실패를 알리는 시험이다(Docs/Design/WholeValueRevert.ko.md 3.9절 — 창 없이): 기본값
// 제공자의 실패와 명령의 거부는 셸 알림 하나이고, 값이 그 사이 바뀐 충돌은 알리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_reset_notice_tests_file {

using editor::InspectorSource;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using inspector_test_fixture::NoticeWindow;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView SpeedFailed = "Could not reset Speed to its default";

// 늘 다르다고 답하고 되돌리기는 실패하는 기준이다.
class RefusingDefaults final : public editor::InspectorDefaultsProvider {
public:
    bool Differs(ObjectHandle, const PropertyPath&) noexcept override {
        return true;
    }

    Result<void> Reset(Span<const ObjectHandle>, const PropertyPath&) noexcept override {
        ++resets;
        return Result<void>::Failure(error);
    }

    ErrorCode error = ErrorCode::PermissionDenied;
    uint32 resets = 0;
};

void SpoilSpeed(Fixture& fixture, ObjectHandle probe, int32 speed) noexcept {
    fixture.WithProbe(probe, [&](InspectorProbeComponent& value) noexcept { value.speed = speed; });
}

} // namespace

TEST(Inspector_ResetFailureIsShown) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper);
    NoticeWindow window(fixture.allocator, shaper.Value());
    REQUIRE(window.ready);
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    SpoilSpeed(fixture, probe, 7);

    InspectorSource source(fixture.allocator);
    source.SetNotifications(&window.notifications);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());

    // 명령의 거부: 열린 편집이 있으면 쓰지 않는다.
    auto opened = fixture.History().Begin("Open");
    REQUIRE(opened);
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(window.LastIs(1, SpeedFailed, "Another edit is still in progress."));
    CHECK(fixture.History().Cancel(opened.Value()));

    // 기본값 제공자의 실패다.
    RefusingDefaults defaults;
    source.SetDefaultsProvider(&defaults);
    source.ReadValues();
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(defaults.resets == 1);
    CHECK(window.LastIs(2, SpeedFailed, "Error: PermissionDenied."));

    // 성공은 알리지 않는다.
    source.SetDefaultsProvider(nullptr);
    source.ReadValues();
    source.OnResetToDefault(source.FindKey(SpeedRow));
    CHECK(window.list->Count() == 2);
}

} // namespace inspector_reset_notice_tests_file

#endif
