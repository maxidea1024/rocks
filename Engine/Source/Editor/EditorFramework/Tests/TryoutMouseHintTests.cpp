#include "../Private/Shell/ShellCommandSets.h"
#include "../Private/Tryout/TryoutMouseHint.h"
#include "ShellNotificationTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>

// 게임 화면의 마우스 안내 글 시험이다(Docs/Design/RocksStrata 53.5b절): 나타났다 사라짐, 게임이
// 마우스를 놓으면 다시 보임, 잡았을 때의 단축키 글, 플레이어가 커서를 보이면 숨음, 아홉 자리.
namespace tryout_mouse_hint_tests_file {

using namespace rocks;
using editor::TryoutMouseHint;
using editor::TryoutMouseHintArgs;
using editor::TryoutMouseHintPosition;

namespace {

constexpr Vec2 HintArea{800.0f, 600.0f};
constexpr float HintMargin = 15.0f;
constexpr float HintTolerance = 0.01f;
// Application이 한 프레임으로 세는 시간보다 짧다.
constexpr double HintFrameSeconds = 0.1;
constexpr uint32 FadeInFrames = 15;
constexpr uint32 FadeOutFrames = 50;

struct HintRig {
    HintRig() noexcept : app(allocator) {
        app.SetClock(clock.Function());
    }

    bool Start(TryoutMouseHintArgs args = {}) noexcept {
        auto shaper = SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(
            allocator, allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<TryoutMouseHint>::TryMake(allocator, allocator);
        if (!shaper || !root || !made) {
            return false;
        }

        args.shaper = shaper.Value();
        hint = made.Value();
        if (!hint->Initialize(args) || !root.Value()->TryAddChild(hint)) {
            return false;
        }

        app.SetRoot(root.Value());
        return Frame(0.0);
    }

    bool Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(HintArea, {}), 1).IsOk();
    }

    bool Frames(uint32 count) noexcept {
        bool stepped = true;
        for (uint32 frame = 0; frame < count; ++frame) {
            stepped = Frame(HintFrameSeconds) && stepped;
        }

        return stepped;
    }

    // 안내 글을 튼 뒤 세지 않는 두 프레임을 지난다.
    bool SkipUncounted() noexcept {
        return Frame(0.0) && Frame(0.0);
    }

    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<TryoutMouseHint> hint;
};

} // namespace

TEST(TryoutMouseHint_FadesInThenOut) {
    HintRig rig;
    REQUIRE(rig.Start());
    TryoutMouseHint& hint = *rig.hint;
    CHECK(hint.GetVisibility() == ui::Visibility::Collapsed);
    CHECK(hint.Initialize({}).Error() == ErrorCode::InvalidArgument);

    hint.Start();
    hint.Sync(true, false);
    REQUIRE(rig.SkipUncounted());
    CHECK(hint.Alpha() == 0.0f);
    REQUIRE(rig.Frames(FadeInFrames / 2));
    const float half = hint.Alpha();
    CHECK(half > 0.0f && half < 1.0f);
    CHECK(hint.GetVisibility() == ui::Visibility::HitTestInvisible);
    REQUIRE(rig.Frames(FadeInFrames / 2 + 2));
    CHECK(hint.Alpha() > half);

    // 이어서 사라진다. 다 사라지면 자리에 없다.
    REQUIRE(rig.SkipUncounted());
    REQUIRE(rig.Frames(FadeOutFrames + 2));
    hint.Sync(true, false);
    CHECK(hint.Alpha() == 0.0f && hint.GetVisibility() == ui::Visibility::Collapsed);

    // 게임이 마우스를 잡아도 보이지 않는다. 놓으면 잡는 방법이 바로 다시 보인다.
    hint.Sync(true, true);
    CHECK(hint.Alpha() == 0.0f);
    hint.Sync(true, false);
    CHECK(hint.Alpha() == 1.0f && hint.GetVisibility() == ui::Visibility::HitTestInvisible);
    REQUIRE(rig.SkipUncounted());
    REQUIRE(rig.Frames(FadeOutFrames / 2));
    CHECK(hint.Alpha() > 0.0f && hint.Alpha() < 1.0f);

    // 플레이어가 커서를 보이면 안내할 것이 없다.
    hint.Sync(false, false);
    CHECK(hint.GetVisibility() == ui::Visibility::Collapsed);
}

TEST(TryoutMouseHint_TellsTheKeysThatFreeTheMouse) {
    SystemAllocator allocator;
    editor::EditorCommands commands(allocator);
    editor::ShellCommandSets sets(allocator);
    REQUIRE(sets.Register(commands));
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, sets.PlayWorld(),
                                                    commands.Bindings());
    REQUIRE(list);
    HintRig rig;
    REQUIRE(rig.Start({.commands = list.Value()}));
    TryoutMouseHint& hint = *rig.hint;
    // 글은 마우스를 잡거나 놓을 때 다시 만든다.
    const auto caught = [&hint]() noexcept {
        hint.Sync(true, false);
        hint.Sync(true, true);
        return hint.Label()->GetText();
    };
    CHECK(hint.Label()->GetText() == "Click for Mouse Control");
    CHECK(caught() == "Shift+F1 for Mouse Cursor");

    // 바꾼 단축키를 따르고, 지웠으면 기본 단축키다.
    const ui::CommandInfo* command = sets.PlayWorld().Find(editor::PlayWorldMouseControlCommand);
    REQUIRE(command != nullptr);
    REQUIRE(commands.Bindings().SetChord(*command, ui::CommandPrimarySlot,
                                         {.key = input::Key::F9, .control = true}));
    CHECK(caught() == "Ctrl+F9 for Mouse Cursor");
    REQUIRE(commands.Bindings().SetChord(*command, ui::CommandPrimarySlot, {}));
    CHECK(caught() == "Shift+F1 for Mouse Cursor");
}

TEST(TryoutMouseHint_SitsAtItsPosition) {
    for (uint32 index = 0; index <= static_cast<uint32>(TryoutMouseHintPosition::BottomRight);
         ++index) {
        HintRig rig;
        REQUIRE(rig.Start({.position = static_cast<TryoutMouseHintPosition>(index)}));
        rig.hint->Start();
        rig.hint->Sync(true, false);
        REQUIRE(rig.Frame(HintFrameSeconds));
        const ui::Geometry& box = rig.hint->Box()->GetGeometry();
        const Vec2 at(box.render.tx, box.render.ty);
        const Vec2 space = HintArea - box.size;
        const auto expected = [](uint32 slot, float room) noexcept {
            return slot == 0 ? HintMargin : (slot == 1 ? room * 0.5f : room - HintMargin);
        };
        CHECK(box.size.x > 0.0f && box.size.y > 0.0f);
        CHECK(math::Abs(at.x - expected(index % 3, space.x)) < HintTolerance);
        CHECK(math::Abs(at.y - expected(index / 3, space.y)) < HintTolerance);
    }
}

} // namespace tryout_mouse_hint_tests_file
