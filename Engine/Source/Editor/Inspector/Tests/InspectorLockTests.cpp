#include "InspectorTestFixture.h"

#include "../Private/InspectorNameArea.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/TextLabel.h>

// Inspector 이름 줄·잠금 시험이다(Docs/Design/RocksStrata 29장 ST6d3a — 창 없이): lockable이
// 아닌 보기는 이름 줄이 없고 잠금이 Unsupported, 대상 없이 잠그면 WrongContext, 잠금·풀림 알림,
// 잠가도 SetTargets는 되고, 대상이 지워지면·ShowMessage·ForgetDocument면 저절로 풀린다. 이름 줄
// 글(하나는 label, 빈 label은 형식 이름, 여럿은 "2 objects")과 잠금 단추 누름이 뒤집기다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_lock_tests_file {

using editor::InspectorNameArea;
using editor::InspectorSource;
using editor::InspectorValueEditors;
using editor::InspectorView;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr Vec2 LockTestViewSize{400.0f, 600.0f};

// 기본 공장 등록부와 시험 셰이퍼, 보기 하나다.
struct LockView {
    LockView(Fixture& fixture, bool lockable) noexcept : registry(fixture.allocator) {
        auto shaped = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        if (!shaped || !editor::RegisterDefaultValueEditors(registry).IsOk()) {
            return;
        }

        shaper = shaped.Value();
        auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator, shaper,
                                                      ui::Platform{});
        if (!made) {
            return;
        }

        view = made.Value();
        ready = view->Initialize({.editors = &registry, .lockable = lockable}).IsOk();
    }

    InspectorValueEditors registry;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<InspectorView> view;
    bool ready = false;
};

// 잠금 알림 기록이다.
struct LockLog {
    int32 calls = 0;
    bool last = false;
};

void RecordLock(InspectorView& view, LockLog& log) noexcept {
    view.SetOnLockChanged(Delegate<void(bool)>::CreateLambda([&log](bool locked) noexcept {
        ++log.calls;
        log.last = locked;
    }));
}

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

void SetActorLabel(Fixture& fixture, ObjectHandle actor, StringView label) noexcept {
    CHECK(fixture.world
              ->With<Actor>(actor, [label](Actor& value) noexcept { return value.SetLabel(label); })
              .IsOk());
}

StringView ShownName(InspectorView& view) noexcept {
    InspectorNameArea* area = view.NameArea();
    if (area == nullptr || area->NameLabel() == nullptr) {
        return {};
    }

    return area->NameLabel()->GetText();
}

} // namespace

TEST(InspectorLock_NotLockableHasNoNameRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle actor = fixture.lastActor;

    LockView plain(fixture, false);
    REQUIRE(plain.ready);
    CHECK(plain.view->NameArea() == nullptr);
    const ObjectHandle one[] = {actor};
    REQUIRE(plain.view->SetTargets(fixture.Targets(one)).IsOk());
    auto locked = plain.view->SetLocked(true);
    REQUIRE(!locked);
    CHECK(locked.Error() == ErrorCode::Unsupported);
    CHECK(!plain.view->IsLocked());
    // 풀기는 lockable이 아니어도 된다(이미 풀려 있다).
    CHECK(plain.view->SetLocked(false).IsOk());
}

TEST(InspectorLock_LockNeedsTargetsAndNotifies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle first = fixture.lastActor;
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.lastActor;

    LockView lockable(fixture, true);
    REQUIRE(lockable.ready);
    InspectorView& view = *lockable.view;
    REQUIRE(view.NameArea() != nullptr);
    LockLog log;
    RecordLock(view, log);

    // 대상 없이 잠그지 않는다.
    auto empty = view.SetLocked(true);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::WrongContext);
    CHECK(log.calls == 0);

    const ObjectHandle one[] = {first};
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(view.SetLocked(true).IsOk());
    CHECK(view.IsLocked());
    CHECK(log.calls == 1);
    CHECK(log.last);
    // 같은 상태는 알리지 않는다.
    REQUIRE(view.SetLocked(true).IsOk());
    CHECK(log.calls == 1);

    // 잠가도 SetTargets는 된다(선택 따르기를 막는 것은 패널 몫이다).
    const ObjectHandle two[] = {first, second};
    REQUIRE(view.SetTargets(fixture.Targets(two)).IsOk());
    CHECK(view.TargetCount() == 2u);
    CHECK(view.IsLocked());

    REQUIRE(view.SetLocked(false).IsOk());
    CHECK(!view.IsLocked());
    CHECK(log.calls == 2);
    CHECK(!log.last);
}

TEST(InspectorLock_DeletedTargetUnlocks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle first = fixture.lastActor;
    const ObjectHandle survivor = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!survivor.IsNull());

    LockView lockable(fixture, true);
    REQUIRE(lockable.ready);
    InspectorView& view = *lockable.view;
    LockLog log;
    RecordLock(view, log);
    const ObjectHandle one[] = {first};
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(view.SetLocked(true).IsOk());

    // 잠근 대상을 지운 뒤 다음 revision(다른 경로의 쓰기)에서 볼 것이 없어 풀린다.
    REQUIRE(fixture.world->DestroyActor(first).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    InspectorSource other(fixture.allocator);
    const ObjectHandle rest[] = {survivor};
    REQUIRE(other.SetTargets(fixture.Targets(rest)).IsOk());
    REQUIRE(other.Handle(other.FindKey(SpeedRow)).Set(Int32Value(fixture.allocator, 5)).IsOk());
    view.FlushPending();
    CHECK(view.TargetCount() == 0u);
    CHECK(!view.IsLocked());
    CHECK(log.calls == 2);
    CHECK(!log.last);
}

TEST(InspectorLock_MessageAndForgetUnlock) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle actor = fixture.lastActor;

    LockView lockable(fixture, true);
    REQUIRE(lockable.ready);
    InspectorView& view = *lockable.view;
    const ObjectHandle one[] = {actor};

    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(view.SetLocked(true).IsOk());
    REQUIRE(view.ShowMessage(Text::FromValue("No level is open")).IsOk());
    CHECK(!view.IsLocked());
    CHECK(view.NameArea()->GetVisibility() == ui::Visibility::Collapsed);

    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(view.NameArea()->GetVisibility() == ui::Visibility::Visible);

    // 빈 선택도 볼 것이 없으니 풀린다.
    REQUIRE(view.SetLocked(true).IsOk());
    REQUIRE(view.SetTargets(fixture.Targets(Span<const ObjectHandle>{})).IsOk());
    CHECK(!view.IsLocked());

    // 문서를 잊으면(문서가 사라질 때 — 이 뒤로 이 문서를 다시 보지 않는다) 풀린다.
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(view.SetLocked(true).IsOk());
    view.ForgetDocument();
    CHECK(!view.IsLocked());
}

TEST(InspectorLock_NameRowText) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle first = fixture.lastActor;
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.lastActor;
    SetActorLabel(fixture, first, "Main Door");

    LockView lockable(fixture, true);
    REQUIRE(lockable.ready);
    InspectorView& view = *lockable.view;

    // 하나는 label이다.
    const ObjectHandle labeled[] = {first};
    REQUIRE(view.SetTargets(fixture.Targets(labeled)).IsOk());
    CHECK(ShownName(view) == "Main Door");

    // 빈 label은 형식 표시 이름이다.
    const ObjectHandle unlabeled[] = {second};
    REQUIRE(view.SetTargets(fixture.Targets(unlabeled)).IsOk());
    CHECK(ShownName(view) == "Inspector Actor");

    // 여럿은 개수다.
    const ObjectHandle both[] = {first, second};
    REQUIRE(view.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(ShownName(view) == "2 objects");
}

TEST(InspectorLock_ButtonToggles) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle actor = fixture.lastActor;

    LockView lockable(fixture, true);
    REQUIRE(lockable.ready);
    InspectorView& view = *lockable.view;
    LockLog log;
    RecordLock(view, log);
    const ObjectHandle one[] = {actor};
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());

    ui::Application app(fixture.allocator);
    app.SetRoot(lockable.view);
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(LockTestViewSize, {}), 1).IsOk());
    const ui::Button* button = view.NameArea()->LockButton();
    REQUIRE(button != nullptr);
    const Vec2 at = button->GetGeometry().render.Apply(button->GetGeometry().size * 0.5f);

    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    CHECK(view.IsLocked());
    CHECK(log.calls == 1);

    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    CHECK(!view.IsLocked());
    CHECK(log.calls == 2);
    app.Shutdown();
}

} // namespace inspector_lock_tests_file

#endif
