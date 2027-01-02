#include "CurveViewTestBench.h"

#include <Base/InitializerList.h>
#include <ToolElements/Curves/CurveGridLines.h>
#include <ToolElements/Curves/CurveViewCommands.h>

// 곡선 화면의 UE 편집 명령 시험이다(Docs/Design/UiToolkit 53.12.11절): 복사와 붙여넣기 셋, 선택,
// 스냅 켜고 끄기, Smart Snap, 접선 맞추기, 뒤집기, 곡선 보관, 축 고정.

namespace rocks::ui {

namespace curve_clipboard_tests_file {

using namespace curve_test_support;

// 함수 포인터가 읽고 쓰는 시험용 클립보드다.
String* clipboardText = nullptr;

Result<void> ReadFakeClipboard(String& output) noexcept {
    return output.TryAssign(clipboardText->View());
}

Result<void> WriteFakeClipboard(StringView text) noexcept {
    return clipboardText->TryAssign(text);
}

struct ClipboardBench : Bench {
    ClipboardBench() noexcept {
        clipboardText = &text;
        platform = {.readClipboardText = &ReadFakeClipboard,
                    .writeClipboardText = &WriteFakeClipboard};
    }

    ~ClipboardBench() {
        clipboardText = nullptr;
    }

    const TangentCurveKey& At(usize curve, usize index) const noexcept {
        return curves[curve].Keys()[index];
    }

    usize Count(usize curve) const noexcept {
        return curves[curve].Keys().Size();
    }

    bool IsAt(usize curve, usize index, double time, double value) const noexcept {
        return index < Count(curve) && Near(static_cast<double>(At(curve, index).time), time) &&
               Near(static_cast<double>(At(curve, index).value), value);
    }

    bool Pick(CurveSource& source, usize index, SelectMode mode = SelectMode::Replace) noexcept {
        return static_cast<bool>(view->Select(KeyAt(source, index), mode));
    }

    String text{allocator};
};

TEST(ToolElements_CurveCopyPasteModes) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    CHECK(!commands.IsEnabled(CurveCutCommand));

    // a의 (2, 0) (5, 0.5)를 현재 시간 6에 붙인다: (6, 0) (9, 0.5). 사이의 (8, 0)은 지운다.
    REQUIRE(bench.Pick(bench.first, 0));
    REQUIRE(bench.Pick(bench.first, 1, SelectMode::Add));
    REQUIRE(commands.Process({.key = input::Key::C, .control = true}, false));
    CHECK(bench.log.begun == 0);
    bench.view->SetCurrentTime(6);
    REQUIRE(commands.Process({.key = input::Key::V, .control = true}, false));
    REQUIRE(bench.Count(0) == 4);
    CHECK(bench.IsAt(0, 0, 2, 0) && bench.IsAt(0, 1, 5, 0.5));
    CHECK(bench.IsAt(0, 2, 6, 0) && bench.IsAt(0, 3, 9, 0.5));
    CHECK(bench.log.begun == 1 && bench.log.kept == 1);
    // 붙인 키만 고른다.
    CHECK(bench.view->Selection().KeyCount() == 2);
    CHECK(bench.view->Selection().ContainsKey(bench.a, bench.KeyAt(bench.first, 3).key));
    CHECK(bench.Count(1) == 2);

    // 합치기는 시간이 겹친 키만 지운다: 5의 키는 남고 9의 키는 바뀐다.
    bench.view->SetCurrentTime(4);
    REQUIRE(commands.Process({.key = input::Key::V, .shift = true, .control = true}, false));
    REQUIRE(bench.Count(0) == 6);
    CHECK(bench.IsAt(0, 1, 4, 0) && bench.IsAt(0, 2, 5, 0.5) && bench.IsAt(0, 4, 7, 0.5));

    // 상대는 첫 키를 앞의 가장 가까운 키(9, 0.5)에 맞춘다.
    bench.view->SetCurrentTime(9.5);
    REQUIRE(commands.Process({.key = input::Key::V, .alt = true}, false));
    CHECK(bench.IsAt(0, 6, 9.5, 0.5) && bench.IsAt(0, 7, 12.5, 1.0));
    bench.app.Shutdown();
}

TEST(ToolElements_CurvePasteIntoSeveralCurves) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    // 고른 키가 없으면 모든 곡선을 원래 시간으로 담는다. 이름이 같으므로 순서대로 짝짓는다.
    REQUIRE(bench.view->CopySelected());
    bench.view->SetCurrentTime(1);
    REQUIRE(bench.view->Paste(CurvePasteMode::Overwrite));
    CHECK(bench.Count(0) == 3 && bench.Count(1) == 2);
    CHECK(bench.IsAt(0, 1, 5, 0.5) && bench.IsAt(1, 0, 2, -0.5));
    CHECK(bench.log.begun == 1);

    // 하나를 복사하면 대상 모두에 붙는다.
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(bench.view->CopySelected());
    bench.view->ClearSelection();
    REQUIRE(bench.view->Paste(CurvePasteMode::Merge));
    CHECK(bench.IsAt(0, 0, 1, 0.5) && bench.IsAt(1, 0, 1, 0.5));

    // 곡선을 정하면 그 곡선에만 붙는다.
    bench.view->SetCurrentTime(9);
    REQUIRE(bench.view->Paste(CurvePasteMode::Overwrite, bench.b));
    CHECK(bench.Count(0) == 4 && bench.Count(1) == 4);
    CHECK(bench.view->Paste(CurvePasteMode::Merge, static_cast<CurveId>(99)).Error() ==
          ErrorCode::NotFound);
    bench.app.Shutdown();
}

TEST(ToolElements_CurvePasteKeepsTimeWithoutCurrentTime) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(bench.view->CopySelected());
    REQUIRE(bench.view->Paste(CurvePasteMode::Merge, bench.b));
    REQUIRE(bench.Count(1) == 3);
    CHECK(bench.IsAt(1, 1, 5, 0.5));
    bench.app.Shutdown();
}

TEST(ToolElements_CurveCutAndTimeLimit) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    REQUIRE(bench.Pick(bench.first, 0));
    REQUIRE(bench.Pick(bench.first, 2, SelectMode::Add));
    REQUIRE(commands.Process({.key = input::Key::X, .control = true}, false));
    CHECK(bench.Count(0) == 1 && bench.log.kept == 1);

    // 길이 6인 키를 한계 0–7 안으로 옮긴다: 현재 시간 5 대신 1에서 시작한다.
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(0, 7)));
    bench.view->SetCurrentTime(5);
    REQUIRE(bench.view->Paste(CurvePasteMode::Merge, bench.a));
    CHECK(bench.IsAt(0, 0, 1, 0) && bench.IsAt(0, 2, 7, 0));

    // 한계보다 길면 붙이지 않는다.
    REQUIRE(bench.view->SetKeyTimeLimit(Interval<double>(0, 3)));
    CHECK(bench.view->Paste(CurvePasteMode::Merge, bench.a).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Count(0) == 3 && bench.log.begun == 2);
    bench.app.Shutdown();
}

TEST(ToolElements_CurvePasteReadsOnlyItsOwnFormat) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.text.TryAssign("some other text"));
    CHECK(bench.view->Paste(CurvePasteMode::Overwrite));
    REQUIRE(bench.text.TryAssign("{\"format\":\"RocksCurveKeys\",\"version\":1,\"absolute\":true,"
                                 "\"curves\":[{\"name\":\"A\",\"keys\":[[0,1,7,0,0,0,0,0,0]]}]}"));
    CHECK(bench.view->Paste(CurvePasteMode::Overwrite).Error() == ErrorCode::CorruptData);
    REQUIRE(bench.text.TryAssign("RocksCurveKeys {"));
    CHECK(bench.view->Paste(CurvePasteMode::Overwrite).Error() == ErrorCode::CorruptData);
    CHECK(bench.log.begun == 0);

    // 키가 읽히면 모양도 그대로다.
    REQUIRE(
        bench.text.TryAssign("{\"format\":\"RocksCurveKeys\",\"version\":1,\"absolute\":true,"
                             "\"curves\":[{\"name\":\"A\",\"keys\":[[4,1,2,2,3,0.5,-2,1,3]]}]}"));
    REQUIRE(bench.view->Paste(CurvePasteMode::Merge, bench.b));
    REQUIRE(bench.Count(1) == 3);
    const TangentCurveKey& key = bench.At(1, 1);
    CHECK(key.interp == CurveInterp::Cubic && key.tangentMode == CurveTangentMode::Break);
    CHECK(key.tangentWeight == CurveTangentWeight::Both);
    CHECK(key.arriveTangent == 0.5f && key.leaveTangent == -2.0f);
    CHECK(key.arriveTangentWeight == 1.0f && key.leaveTangentWeight == 3.0f);
    bench.app.Shutdown();
}

TEST(ToolElements_CurveClipboardCommandsNeedPlatform) {
    Bench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SelectAll());
    const CommandList& commands = bench.view->Commands();
    CHECK(!commands.IsEnabled(CurveCopyCommand) && !commands.IsEnabled(CurvePasteCommand));
    CHECK(bench.view->CopySelected().Error() == ErrorCode::NotReady);
    CHECK(bench.view->Paste(CurvePasteMode::Merge).Error() == ErrorCode::NotReady);
    bench.app.Shutdown();
}

TEST(ToolElements_CurveSelectionCommands) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    const CurveSelection& selection = bench.view->Selection();
    // 고른 키가 없는 곡선은 뒤집지 않는다.
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(commands.Process({.key = input::Key::I, .control = true}, false));
    CHECK(selection.KeyCount() == 2);
    CHECK(!selection.ContainsKey(bench.a, bench.KeyAt(bench.first, 1).key));
    CHECK(!selection.ContainsKey(bench.b, bench.KeyAt(bench.second, 0).key));

    // 현재 시간의 키는 양쪽에 모두 든다.
    bench.view->SetCurrentTime(5);
    REQUIRE(commands.Process({.key = input::Key::RightBracket, .control = true}, false));
    CHECK(selection.KeyCount() == 3);
    REQUIRE(commands.Process({.key = input::Key::LeftBracket, .control = true}, false));
    CHECK(selection.KeyCount() == 3);
    CHECK(selection.ContainsKey(bench.b, bench.KeyAt(bench.second, 0).key));
    CHECK(bench.log.begun == 0);
    bench.app.Shutdown();
}

TEST(ToolElements_CurveSnapToggles) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    bench.view->SetTimeSnap(0.5);
    CHECK(commands.IsChecked(CurveToggleTimeSnapCommand));
    REQUIRE(commands.Execute(CurveToggleTimeSnapCommand));
    CHECK(bench.view->Snap().time == 0);
    REQUIRE(commands.Execute(CurveToggleTimeSnapCommand));
    CHECK(bench.view->Snap().time == 0.5);

    // 값 간격을 정하지 않았으면 보이는 격자에 붙는다. 높이 200 px, 값 -1–1의 큰 선은 0.5, 작은 선은
    // 0.125 간격이다.
    REQUIRE(commands.Execute(CurveToggleValueSnapCommand));
    CHECK(bench.view->IsValueSnapEnabled() && bench.view->Snap().value == 0);
    REQUIRE(bench.Drag(bench.Bench::At(5, 0.5), bench.Bench::At(5, 0.22)));
    const double value = static_cast<double>(bench.At(0, 1).value);
    Array<CurveGridLine> lines(bench.allocator);
    auto step = BuildCurveGridLines(bench.view->Space().Value(), 200, 40, lines);
    REQUIRE(step);
    const double grid = step.Value() / CurveGridMinorDivisions;
    CHECK(Near(value, math::Round(0.22 / grid) * grid));
    bench.view->SetValueSnap(0.3);
    CHECK(bench.view->Snap().value == 0.3);
    bench.app.Shutdown();
}

TEST(ToolElements_CurveAxisLock) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    CHECK(commands.IsChecked(CurveAxisBothCommand));
    REQUIRE(commands.Execute(CurveAxisTimeCommand));
    CHECK(commands.IsChecked(CurveAxisTimeCommand) && !commands.IsChecked(CurveAxisBothCommand));
    REQUIRE(bench.Drag(bench.Bench::At(5, 0.5), bench.Bench::At(6, 0.1)));
    CHECK(bench.IsAt(0, 1, 6, 0.5));
    REQUIRE(commands.Execute(CurveAxisValueCommand));
    REQUIRE(bench.Drag(bench.Bench::At(6, 0.5), bench.Bench::At(7, 0.2)));
    CHECK(bench.IsAt(0, 1, 6, 0.2));
    bench.app.Shutdown();
}

TEST(ToolElements_CurveSmartSnap) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    REQUIRE(bench.view->SelectAll());
    CHECK(!commands.IsEnabled(CurveSmartSnapCommand));
    bench.view->SetTimeSnap(1);
    bench.first.guarded = false;
    // a: (2, 0) (4.8, 0.48) (4.9, 0.49) (5.5, 0.4) (8, 0).
    REQUIRE(Bench::AddKey(bench.first, 4.8, 0.48) && Bench::AddKey(bench.first, 4.9, 0.49));
    REQUIRE(
        bench.first.RemoveKeys({&*Optional<CurveKeyHandle>(bench.KeyAt(bench.first, 3).key), 1}));
    REQUIRE(Bench::AddKey(bench.first, 5.3, 0.4));
    bench.first.guarded = true;
    bench.view->Refresh();
    bench.view->ClearSelection();
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(bench.Pick(bench.first, 2, SelectMode::Add));
    const double expected = bench.first.Evaluate(5);
    REQUIRE(commands.Process({.key = input::Key::H, .control = true}, false));
    // 4.8과 4.9 가운데 가까운 4.9만 5로 간다. 고르지 않은 5.3은 그대로다.
    REQUIRE(bench.Count(0) == 4);
    CHECK(bench.IsAt(0, 1, 5, expected) && bench.IsAt(0, 2, 5.3, 0.4));
    CHECK(bench.view->Selection().KeyCount() == 1);
    CHECK(bench.log.kept == 1);

    // 이미 프레임에 있으면 묶음을 열지 않는다.
    REQUIRE(commands.Process({.key = input::Key::H, .control = true}, false));
    CHECK(bench.log.begun == 1);
    bench.app.Shutdown();
}

TEST(ToolElements_CurveMatchTangentsAndFlip) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    bench.first.guarded = false;
    const CurveKeyEdit edit{.handle = bench.KeyAt(bench.first, 0).key,
                            .interp = CurveInterp::Cubic,
                            .tangentMode = CurveTangentMode::Break,
                            .arriveTangent = 0.25f,
                            .leaveTangent = 0.75f};
    REQUIRE(bench.first.EditKeys({&edit, 1}, EditChange::Final));
    bench.first.guarded = true;

    // 모양이 이미 같은 b는 바뀌지 않는다.
    REQUIRE(commands.Execute(CurveMatchLastToFirstCommand));
    CHECK(bench.At(0, 2).interp == CurveInterp::Cubic);
    CHECK(bench.At(0, 2).arriveTangent == 0.25f && bench.At(0, 2).leaveTangent == 0.75f);
    CHECK(bench.second.final == 0 && bench.log.kept == 1);

    // 시간을 뒤집으면 접선을 바꿔 끼우고 부호를 바꾼다. 2의 키가 8로 간다.
    REQUIRE(bench.view->SetSelectedTime(0));
    REQUIRE(commands.Execute(CurveFlipHorizontalCommand));
    REQUIRE(bench.Count(0) == 3);
    CHECK(bench.IsAt(0, 1, 5, 0.5) && bench.IsAt(0, 2, 8, 0));
    CHECK(bench.At(0, 2).arriveTangent == -0.75f && bench.At(0, 2).leaveTangent == -0.25f);
    // 2–5 구간이 곡선 보간이었으므로 이제 5–8 구간이 곡선 보간이다.
    CHECK(bench.At(0, 1).interp == CurveInterp::Cubic);
    CHECK(bench.At(0, 0).interp == CurveInterp::Linear);

    // 값은 곡선의 값 범위 안에서 뒤집는다. 평평한 b는 그대로다.
    const Interval<double> range = *bench.first.ValueRange();
    REQUIRE(commands.Execute(CurveFlipVerticalCommand));
    CHECK(bench.IsAt(0, 1, 5, range.max - 0.5 + range.min));
    CHECK(bench.At(0, 2).arriveTangent == 0.75f);
    CHECK(bench.IsAt(1, 0, 2, -0.5));
    bench.app.Shutdown();
}

TEST(ToolElements_CurveBuffer) {
    ClipboardBench bench;
    REQUIRE(bench.Make());
    const CommandList& commands = bench.view->Commands();
    CHECK(!commands.IsEnabled(CurveApplyBufferedCommand));
    CHECK(bench.view->ApplyBufferedCurves().Error() == ErrorCode::NotFound);

    // a만 보관한다.
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(commands.Execute(CurveBufferCommand));
    CHECK(bench.view->BufferedCurveCount() == 1 && bench.log.begun == 0);
    REQUIRE(bench.Paint());
    REQUIRE(bench.view->SetSelectedValue(0.9));
    REQUIRE(commands.Execute(CurveSwapBufferedCommand));
    CHECK(bench.Count(0) == 3 && bench.IsAt(0, 1, 5, 0.5));
    // 바꾸기 전의 곡선이 대신 보관됐다.
    REQUIRE(bench.Pick(bench.first, 1));
    REQUIRE(commands.Execute(CurveApplyBufferedCommand));
    CHECK(bench.IsAt(0, 1, 5, 0.9) && bench.IsAt(1, 0, 2, -0.5));
    CHECK(bench.view->BufferedCurveCount() == 1);
    CHECK(bench.log.kept == 3 && bench.log.dropped == 0);

    // 같은 이름을 다시 보관하면 전의 것을 대신한다.
    bench.view->ClearSelection();
    REQUIRE(commands.Execute(CurveBufferCommand));
    CHECK(bench.view->BufferedCurveCount() == 2);
    bench.app.Shutdown();
}

} // namespace curve_clipboard_tests_file

} // namespace rocks::ui
