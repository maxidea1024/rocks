#include "AnimationBlendWindowTestBench.h"

#include "../Private/Blend/AnimationBlendSampleText.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/NumericEntryBox.h>

// 표본의 명령과 메뉴의 시험이다(Docs/Design/AnimationBlend 10.5.2, 10.5.5, 10.10절).
namespace rocks::editor::animation_blend_grid_commands_tests {

using namespace animation_blend_window_test_support;

TEST(EditorAnimation_BlendCommandsStartRules) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.commands->Start(bench.CommandArgs(&bench.shell.commands)).Error() ==
          ErrorCode::AlreadyExists);
    const auto start = [&](AnimationBlendGridCommands::StartArgs&& args) noexcept {
        auto made = SharedPtr<AnimationBlendGridCommands>::TryMake(bench.screen.allocator,
                                                                   bench.screen.allocator);
        return made ? made.Value()->Start(Move(args)).Error() : ErrorCode::OutOfMemory;
    };
    auto noEdits = bench.CommandArgs(&bench.shell.commands);
    noEdits.edits = nullptr;
    CHECK(start({}) == ErrorCode::InvalidArgument);
    CHECK(start(Move(noEdits)) == ErrorCode::InvalidArgument);

    // 읽기 전용인 화면에는 메뉴와 키가 없다.
    auto readOnly = bench.CommandArgs(&bench.shell.commands);
    auto grid = SharedPtr<AnimationBlendGrid>::TryMake(bench.screen.allocator,
                                                       bench.screen.allocator, readOnly.shaper);
    REQUIRE(grid && grid.Value()->Initialize({.source = nullptr, .readOnly = true}));
    readOnly.grid = grid.Value();
    CHECK(start(Move(readOnly)) == ErrorCode::InvalidArgument);
}

TEST(EditorAnimation_BlendCommandsWithoutShell) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    bench.commands->Release();
    REQUIRE(bench.StartCommands(nullptr));
    REQUIRE(bench.screen.Click(bench.Place(300)) && bench.screen.Key(input::Key::Delete));
    CHECK(bench.assets.edits.Samples().Size() == 2);
    // 셋의 항목만 없다.
    REQUIRE(bench.OpenMenu(bench.Place(300)));
    CHECK(!bench.HasRow("Delete") && !bench.HasRow("Copy") && bench.HasRow("Open Asset") &&
          bench.HasRow("Show Sample Names"));
}

TEST(EditorAnimation_BlendCommandsKeys) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.assets.edits;
    const usize records = bench.assets.History().UndoCount();
    // 고른 것이 없으면 아무 일도 없다.
    REQUIRE(bench.screen.Click(bench.Place(450)));
    REQUIRE(bench.Control(input::Key::C) && bench.screen.Key(input::Key::Delete));
    CHECK(TestClipboard::Get().text.IsEmpty() && edits.Samples().Size() == 2);

    REQUIRE(bench.screen.Click(bench.Place(300)) && bench.Control(input::Key::C));
    CHECK(IsAnimationBlendSampleText(TestClipboard::Get().text.View()));
    CHECK(bench.View().Selected() == Optional<uint32>(1));
    CHECK(bench.assets.History().UndoCount() == records);

    // 자르면 고르기가 풀린다.
    TestClipboard::Get().text.Clear();
    REQUIRE(bench.Control(input::Key::X));
    CHECK(IsAnimationBlendSampleText(TestClipboard::Get().text.View()));
    CHECK(edits.Samples().Size() == 1 && !bench.View().Selected());
    CHECK(bench.assets.History().UndoCount() == records + 1);

    // 포인터의 자리에 붙이고 그것을 고른다.
    REQUIRE(bench.Refresh() && bench.screen.MoveTo(bench.Place(500)));
    REQUIRE(bench.Control(input::Key::V));
    REQUIRE(edits.Samples().Size() == 2);
    CHECK(Near(edits.Samples()[1].position.x, 500, 0.01) && ShowsAs(edits.SampleName(1), "Run"));
    CHECK(bench.View().Selected() == Optional<uint32>(1));

    // 앞 표본을 지워도 당겨진 표본이 고른 것이 되지 않는다.
    REQUIRE(bench.Refresh() && bench.screen.Click(bench.Place(0)));
    REQUIRE(bench.View().Selected() == Optional<uint32>(0));
    REQUIRE(bench.screen.Key(input::Key::Delete));
    CHECK(edits.Samples().Size() == 1 && !bench.View().Selected());
    CHECK(bench.assets.History().UndoCount() == records + 3);
    CHECK(bench.assets.failures == 0 && bench.notices == 0);
}

TEST(EditorAnimation_BlendCommandsPasteRefused) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    bench.commands->Run(GenericCopyCommand, {});
    // 다른 표본의 자리다.
    bench.commands->Run(GenericPasteCommand, Vec2d{0, 0});
    CHECK(bench.assets.failures == 1 && bench.assets.edits.Samples().Size() == 2);
    CHECK(ShowsAs(bench.assets.lastFailure, "Another sample is already at this position."));
    CHECK(bench.View().Selected() == Optional<uint32>(1));

    // 쓸 수 있는 축이 없으면 붙일 자리도 없다.
    REQUIRE(bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                [](AnimationBlend& blend) noexcept {
                                                    blend.axes[0].max = blend.axes[0].min;
                                                    return true;
                                                }) &&
            bench.Refresh());
    CHECK(!bench.View().PointerValue());
    bench.commands->Run(GenericPasteCommand, bench.View().PointerValue());
    CHECK(bench.assets.failures == 2 && bench.assets.edits.Samples().Size() == 2);
    CHECK(ShowsAs(bench.assets.lastFailure,
                  "Fix the range and the grid divisions of the axis first."));
}

TEST(EditorAnimation_BlendCommandsSampleMenu) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.Place(300)));
    CHECK(bench.View().Selected() == Optional<uint32>(1));
    for (const StringView text : {"Cut", "Copy", "Delete", "Open Asset", "Browse to Asset"}) {
        CHECK(bench.HasRow(text));
    }

    // 축이 하나면 삼각형과 맞춤이 없다.
    CHECK(!bench.HasRow("Paste") && bench.HasRow("Show Sample Names"));
    CHECK(!bench.HasRow("Show Triangulation") && !bench.HasRow("Stretch Grid to Fit"));
    REQUIRE(bench.Invoke("Open Asset"));
    CHECK(bench.opened == FixedId(RunId) && bench.browsed.IsNull());
    REQUIRE(bench.OpenMenu(bench.Place(0)) && bench.Invoke("Browse to Asset"));
    CHECK(bench.browsed == FixedId(WalkId));
    REQUIRE(bench.OpenMenu(bench.Place(300)) && bench.Invoke("Copy"));
    CHECK(IsAnimationBlendSampleText(TestClipboard::Get().text.View()));
    REQUIRE(bench.OpenMenu(bench.Place(300)) && bench.Invoke("Delete"));
    CHECK(bench.assets.edits.Samples().Size() == 1 && !bench.View().Selected());
    REQUIRE(bench.OpenMenu(bench.Place(0)) && bench.Invoke("Cut"));
    CHECK(bench.assets.edits.Samples().IsEmpty());
}

TEST(EditorAnimation_BlendCommandsPasteFromMenu) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    // 붙일 글이 없으면 꺼져 있다.
    REQUIRE(bench.OpenMenu(bench.Place(450)));
    CHECK(!bench.HasRow("Copy") && !bench.HasRow("Open Asset") && bench.HasRow("Paste"));
    CHECK(!bench.Invoke("Paste"));

    REQUIRE(bench.Select(1));
    bench.commands->Run(GenericCopyCommand, {});
    REQUIRE(bench.OpenMenu(bench.Place(450)));
    // 메뉴의 항목으로 가는 동안 포인터가 움직여도 메뉴를 연 자리다.
    REQUIRE(bench.screen.MoveTo(bench.Place(100)) && bench.Invoke("Paste"));
    REQUIRE(bench.assets.edits.Samples().Size() == 3);
    CHECK(Near(bench.assets.edits.Samples()[2].position.x, 450, 0.01));
    CHECK(bench.View().Selected() == Optional<uint32>(2));
}

TEST(EditorAnimation_BlendCommandsViewOptions) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && !bench.grid->Options().showsNames);
    int32 changed = 0;
    bench.grid->SetOnOptionsChanged(
        AnimationBlendGrid::ChangedHandler::CreateLambda([&changed]() noexcept { ++changed; }));
    REQUIRE(bench.OpenMenu(bench.Place(450)) && bench.Row("Show Sample Names") != nullptr);
    CHECK(!bench.Row("Show Sample Names")->IsChecked());
    REQUIRE(bench.Invoke("Show Sample Names"));
    CHECK(bench.grid->Options().showsNames && changed == 1);
    REQUIRE(bench.OpenMenu(bench.Place(450)) && bench.Row("Show Sample Names") != nullptr);
    CHECK(bench.Row("Show Sample Names")->IsChecked());
}

TEST(EditorAnimation_BlendCommandsReadOnlyAsset) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    bench.assets.document->SetReadOnly(true);
    CHECK(bench.commands->CanRun(GenericCopyCommand));
    CHECK(!bench.commands->CanRun(GenericCutCommand));
    CHECK(!bench.commands->CanRun(GenericDeleteCommand));
    bench.commands->Run(GenericCopyCommand, {});
    CHECK(!bench.commands->CanRun(GenericPasteCommand));
    bench.commands->Run(GenericDeleteCommand, {});
    CHECK(bench.assets.edits.Samples().Size() == 2 && bench.assets.failures == 0);
    bench.assets.document->SetReadOnly(false);
    CHECK(bench.commands->CanRun(GenericPasteCommand));
    // 표본의 명령이 아니다.
    CHECK(!bench.commands->CanRun(GenericRenameCommand));
}

TEST(EditorAnimation_BlendCommandsClipboardFailures) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    // 복사하지 못하면 자르지도 않는다.
    TestClipboard::Get().failsWrite = true;
    bench.commands->Run(GenericCutCommand, {});
    CHECK(bench.notices == 1 && bench.assets.edits.Samples().Size() == 2);
    CHECK(ShowsAs(bench.lastNotice, "The blend sample could not be copied."));
    TestClipboard::Get().failsWrite = false;
    bench.commands->Run(GenericCopyCommand, {});
    TestClipboard::Get().failsRead = true;
    CHECK(!bench.commands->CanRun(GenericPasteCommand));
    TestClipboard::Get().failsRead = false;
    CHECK(bench.commands->CanRun(GenericPasteCommand) && bench.notices == 1);
}

TEST(EditorAnimation_BlendCommandsDoubleClickOpens) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    const auto twice = [&](double speed) noexcept {
        return bench.screen.Send(ui::PointerEventType::Down, bench.Place(speed),
                                 input::MouseButton::Left, 2) &&
               bench.screen.Up(bench.Place(speed));
    };
    REQUIRE(twice(450));
    CHECK(bench.opened.IsNull());
    REQUIRE(twice(300));
    CHECK(bench.opened == FixedId(RunId));
}

TEST(EditorAnimation_BlendCommandsRelease) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.Place(300)));
    bench.commands->Release();
    CHECK(!bench.View().Menu()->IsOpen() && !bench.commands->CanRun(GenericDeleteCommand));
    REQUIRE(bench.screen.Click(bench.Place(300)) && bench.screen.Key(input::Key::Delete));
    REQUIRE(bench.screen.Click(bench.Place(300), input::MouseButton::Right));
    CHECK(!bench.View().Menu()->IsOpen() && bench.assets.edits.Samples().Size() == 2);
}

// Open Asset과 알림이 창을 닫아도 된다.
TEST(EditorAnimation_BlendCommandsHandlersMayClose) {
    const auto restart = [](BlendWindowBench& bench) noexcept {
        bench.commands->Release();
        auto made = SharedPtr<AnimationBlendGridCommands>::TryMake(bench.screen.allocator,
                                                                   bench.screen.allocator);
        auto args = bench.CommandArgs(&bench.shell.commands);
        args.openAsset =
            AnimationBlendGridCommands::AssetHandler::CreateLambda([&bench](AssetId clip) noexcept {
                bench.opened = clip;
                bench.CloseParts();
            });
        bench.commands = made ? made.Value() : SharedPtr<AnimationBlendGridCommands>();
        return bench.commands && bench.commands->Start(Move(args));
    };
    {
        BlendWindowBench bench;
        REQUIRE(bench.ready && restart(bench));
        const Vec2 run = bench.Place(300);
        REQUIRE(bench.screen.Send(ui::PointerEventType::Down, run, input::MouseButton::Left, 2) &&
                bench.screen.Up(run));
        CHECK(bench.opened == FixedId(RunId) && !bench.commands);
    }

    {
        BlendWindowBench bench;
        REQUIRE(bench.ready && restart(bench) && bench.OpenMenu(bench.Place(300)));
        REQUIRE(bench.Invoke("Open Asset"));
        CHECK(bench.opened == FixedId(RunId) && !bench.commands);
    }

    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.screen.Click(bench.Place(300)));
    bench.closesOnNotice = true;
    TestClipboard::Get().failsWrite = true;
    REQUIRE(bench.Control(input::Key::X));
    CHECK(bench.notices == 1 && !bench.commands && bench.assets.edits.Samples().Size() == 2);
}

// 축 값 칸에서 누른 키는 표본의 명령이 아니다.
TEST(EditorAnimation_BlendCommandsStayOutOfFields) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    ui::SpinBox& spin = *bench.grid->Fields()->Box(0)->Spin();
    const ui::Geometry& geometry = spin.GetGeometry();
    REQUIRE(bench.screen.Click(geometry.render.Apply(geometry.size * 0.5f)) && spin.IsEditing());
    // 칸의 글을 자른다.
    REQUIRE(bench.Control(input::Key::X) && bench.screen.Key(input::Key::Delete));
    CHECK(bench.assets.edits.Samples().Size() == 2);
    CHECK(!TestClipboard::Get().text.IsEmpty() &&
          !IsAnimationBlendSampleText(TestClipboard::Get().text.View()));
}

// 칸과 끌기가 에셋을 고치고, 되돌리면 칸의 값도 돌아온다.
TEST(EditorAnimation_BlendWindowEditsTheAsset) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    ui::NumericEntryBox& box = *bench.grid->Fields()->Box(0);
    CHECK(box.Value().ValueOr(-1.0) == 300.0);
    REQUIRE(
        box.Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 400.0}) &&
        bench.Refresh());
    CHECK(bench.assets.Stored(1) == 400.0f && box.Value().ValueOr(-1.0) == 400.0);
    REQUIRE(bench.screen.Down(bench.Place(400)) && bench.screen.MoveTo(bench.Place(550)) &&
            bench.screen.Up(bench.Place(550)) && bench.Refresh());
    CHECK(Near(bench.assets.Stored(1), 550, 0.01) && Near(box.Value().ValueOr(-1.0), 550, 0.01));
    REQUIRE(bench.assets.History().Undo() && bench.Refresh());
    CHECK(bench.assets.Stored(1) == 400.0f && box.Value().ValueOr(-1.0) == 400.0);
    REQUIRE(bench.assets.History().Undo() && bench.Refresh());
    CHECK(bench.assets.Stored(1) == 300.0f && box.Value().ValueOr(-1.0) == 300.0);
    CHECK(bench.View().Selected() == Optional<uint32>(1) && bench.assets.failures == 0);
}

} // namespace rocks::editor::animation_blend_grid_commands_tests
