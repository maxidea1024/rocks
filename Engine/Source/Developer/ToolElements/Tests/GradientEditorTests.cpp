#include "CurveViewTestBench.h"

#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Menus/MenuRow.h>

// 그라데이션 편집기 시험이다(Docs/Design/UiToolkit 53.12.6절): 정지점 짝짓기, 넣기·옮기기·지우기,
// 짝 없는 키 채우기, 색 고르기 창의 한 묶음과 취소, 실패하면 모두 되돌리기.

namespace rocks::ui {

namespace gradient_editor_tests_file {

using namespace curve_test_support;

// 막대가 x 6.5–206.5라 시간 0–1이 200 px다. 색 줄은 y 0–16, 불투명도 줄은 59–75다.
constexpr Vec2 GradientView{213, 75};

class ChannelSource final : public TangentCurveSource {
public:
    ChannelSource(Allocator& allocator, TangentCurve& curve) noexcept
        : TangentCurveSource(allocator, curve, Text::FromValue("Channel"), LinearColor::White()) {
    }

    Result<CurveKeyHandle> AddKey(double time, double value,
                                  const CurveKeyShape& shape) noexcept override {
        return refuse ? Result<CurveKeyHandle>::Failure(ErrorCode::Unsupported)
                      : TangentCurveSource::AddKey(time, value, shape);
    }

    Result<void> MoveKeys(Span<const CurveKeyMove> moves, EditChange change) noexcept override {
        return refuse ? Result<void>::Failure(ErrorCode::Unsupported)
                      : TangentCurveSource::MoveKeys(moves, change);
    }

    bool refuse = false;
};

struct GradientBench {
    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    TangentCurve curves[4]{TangentCurve(allocator), TangentCurve(allocator),
                           TangentCurve(allocator), TangentCurve(allocator)};
    ChannelSource red{allocator, curves[0]};
    ChannelSource green{allocator, curves[1]};
    ChannelSource blue{allocator, curves[2]};
    ChannelSource alpha{allocator, curves[3]};
    SharedPtr<GradientEditor> editor;
    Vec2 view = GradientView;

    static bool AddKey(ChannelSource& source, double time, double value) noexcept {
        return source.AddKey(time, value, {.interp = CurveInterp::Linear}).IsOk();
    }

    bool AddColor(double time, const LinearColor& color) noexcept {
        return AddKey(red, time, static_cast<double>(color.r)) &&
               AddKey(green, time, static_cast<double>(color.g)) &&
               AddKey(blue, time, static_cast<double>(color.b));
    }

    bool Make(const GradientEditor::Args& args = {}) noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!shaper || !host) {
            return false;
        }

        auto made =
            SharedPtr<GradientEditor>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        GradientEditor::Args used = args;
        used.fontSize = 8;
        used.listener = &log;
        if (!made || !made.Value()->Initialize(used) || !host.Value()->TryAddChild(made.Value()) ||
            !made.Value()->SetSources({&red, &green, &blue, &alpha})) {
            return false;
        }

        editor = made.Value();
        app.SetRoot(host.Value());
        return Paint();
    }

    // 0에 빨강, 0.5에 초록, 1에 파랑이고 불투명도 정지점은 없다.
    bool MakeThree() noexcept {
        return AddColor(0, {1, 0, 0, 1}) && AddColor(0.5, {0, 1, 0, 1}) &&
               AddColor(1, {0, 0, 1, 1}) && Make();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(view, {}), 1));
    }

    bool Send(PointerEventType type, Vec2 at, input::MouseButton button = input::MouseButton::Left,
              uint8 clicks = 1) noexcept {
        PointerEvent event{type, at};
        event.button = button;
        event.clickCount = clicks;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, at, button) && Send(PointerEventType::Up, at, button);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Tap(input::Key key) noexcept {
        return Key(key) && Key(key, false) && Paint();
    }

    Span<const GradientStopMark> Colors() const noexcept {
        return editor->Stops(GradientStopKind::Color);
    }

    Span<const GradientStopMark> Opacities() const noexcept {
        return editor->Stops(GradientStopKind::Opacity);
    }
};

TEST(ToolElements_GradientEditorPairsColorKeys) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    REQUIRE(bench.Colors().Size() == 3);
    CHECK(bench.Opacities().IsEmpty());
    CHECK(!bench.editor->HasUnpairedKeys());
    CHECK(bench.Colors()[1].time == 0.5);
    CHECK(bench.editor->ColorAt(0.25) == LinearColor(0.5f, 0.5f, 0, 1));
    CHECK(bench.editor->StopPosition(bench.Colors()[1]) == Vec2(106.5f, 8));

    // 녹색 키 하나가 어긋나면 그 자리는 정지점이 아니다. 밖에서 바꾼 것도 알아챈다.
    Array<CurveKeyView> keys(bench.allocator);
    REQUIRE(bench.green.ReadKeys(keys) && keys.Size() == 3);
    const CurveKeyMove move{keys[1].handle, 0.6, 1};
    REQUIRE(bench.green.MoveKeys({&move, 1}, EditChange::Final));
    bench.editor->Refresh();
    REQUIRE(bench.Colors().Size() == 2);
    CHECK(bench.Colors()[0].time == 0 && bench.Colors()[1].time == 1);
    CHECK(bench.editor->HasUnpairedKeys());

    // 그 시간에 넣으면 빠진 채널만 채운다.
    REQUIRE(bench.editor->AddStop(GradientStopKind::Color, 0.6));
    REQUIRE(bench.Colors().Size() == 3);
    CHECK(Near(bench.Colors()[1].time, 0.6));
    CHECK(bench.curves[0].Keys().Size() == 4 && bench.curves[1].Keys().Size() == 3);
    CHECK(bench.curves[1].Keys()[1].value == 1.0f);
    CHECK(bench.editor->HasUnpairedKeys());
}

TEST(ToolElements_GradientEditorAddsStopsOnClick) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    // 지금 색으로 넣고 고른다.
    REQUIRE(bench.Click({56.5f, 8}));
    REQUIRE(bench.Colors().Size() == 4);
    CHECK(Near(bench.Colors()[1].time, 0.25));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].value), 0.5));
    REQUIRE(bench.editor->Selected());
    CHECK(bench.editor->Selected()->SameKeys(bench.Colors()[1]));
    CHECK(bench.log.kept == 1);

    // 불투명도 키가 없던 곡선은 1에서 시작한다.
    REQUIRE(bench.Click({106.5f, 67}));
    REQUIRE(bench.Opacities().Size() == 1);
    CHECK(bench.curves[3].Keys()[0].value == 1.0f);
    CHECK(bench.editor->Selected()->kind == GradientStopKind::Opacity);

    // Ctrl은 흰색, Alt는 투명이다.
    REQUIRE(bench.Key(input::Key::LeftControl) && bench.Click({156.5f, 8}) &&
            bench.Key(input::Key::LeftControl, false));
    CHECK(bench.editor->ColorAt(0.75) == LinearColor(1, 1, 1, 1));
    REQUIRE(bench.Key(input::Key::LeftAlt) && bench.Click({156.5f, 67}) &&
            bench.Key(input::Key::LeftAlt, false));
    CHECK(bench.editor->ColorAt(0.75) == LinearColor(1, 1, 1, 0));

    // 막대를 누르면 선택만 푼다.
    const int32 begun = bench.log.begun;
    REQUIRE(bench.Click({100, 37}));
    CHECK(!bench.editor->Selected() && bench.log.begun == begun);
    // 같은 자리에 또 넣으면 있던 것을 고른다.
    REQUIRE(bench.editor->AddStop(GradientStopKind::Color, 0.5));
    CHECK(bench.editor->Selected() && bench.log.begun == begun);
}

TEST(ToolElements_GradientEditorDragsStops) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    // 가운데에서 3 px 벗어나 눌러도 정지점이 튀지 않는다.
    REQUIRE(bench.Send(PointerEventType::Down, {109.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {129.5f, 8}));
    CHECK(bench.editor->IsDraggingStop());
    CHECK(Near(bench.Colors()[1].time, 0.6));
    CHECK(bench.log.open);
    REQUIRE(bench.Send(PointerEventType::Up, {149.5f, 40}));
    CHECK(Near(bench.Colors()[1].time, 0.7));
    CHECK(Near(static_cast<double>(bench.curves[2].Keys()[1].time), 0.7));
    CHECK(bench.log.kept == 1 && !bench.log.open);

    // Esc는 처음 자리다.
    REQUIRE(bench.Send(PointerEventType::Down, {146.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {46.5f, 8}));
    CHECK(Near(bench.Colors()[1].time, 0.2));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.Colors()[1].time, 0.7));
    CHECK(bench.log.dropped == 1 && !bench.editor->IsDraggingStop());
    REQUIRE(bench.Send(PointerEventType::Up, {46.5f, 8}));
    CHECK(Near(bench.Colors()[1].time, 0.7));

    // 범위 밖으로 끌면 끝에 멈추고, 그 자리의 정지점을 대신한다.
    REQUIRE(bench.Send(PointerEventType::Down, {146.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {300, 8}));
    REQUIRE(bench.Send(PointerEventType::Up, {300, 8}));
    REQUIRE(bench.Colors().Size() == 2);
    CHECK(bench.Colors()[1].time == 1);
    CHECK(bench.editor->ColorAt(1) == LinearColor(0, 1, 0, 1));
    CHECK(bench.log.kept == 2);

    REQUIRE(bench.Tap(input::Key::Delete));
    REQUIRE(bench.Colors().Size() == 1);
    CHECK(!bench.editor->Selected() && bench.log.kept == 3);
}

TEST(ToolElements_GradientEditorRestoresEveryChannelOnFailure) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    bench.blue.refuse = true;
    CHECK(!bench.editor->AddStop(GradientStopKind::Color, 0.25));
    CHECK(bench.curves[0].Keys().Size() == 3 && bench.curves[1].Keys().Size() == 3);
    REQUIRE(bench.editor->Select(GradientStopKind::Color, 1));
    CHECK(!bench.editor->SetSelectedTime(0.7));
    CHECK(!bench.editor->SetSelectedColor({1, 1, 1, 1}));
    CHECK(bench.curves[0].Keys()[1].time == 0.5f && bench.curves[1].Keys()[1].time == 0.5f);
    CHECK(bench.curves[0].Keys()[1].value == 0.0f);
    CHECK(bench.log.kept == 0 && bench.log.dropped == 3 && !bench.log.open);
    bench.blue.refuse = false;

    // 읽기 전용이면 보이기만 한다.
    bench.red.SetReadOnly(true);
    auto locked = bench.editor->AddStop(GradientStopKind::Color, 0.25);
    CHECK(!locked && locked.Error() == ErrorCode::Unsupported);
    REQUIRE(bench.Send(PointerEventType::Down, {106.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {146.5f, 8}));
    CHECK(!bench.editor->IsDraggingStop());
    REQUIRE(bench.Send(PointerEventType::Up, {146.5f, 8}));
    CHECK(bench.Colors()[1].time == 0.5 && bench.log.begun == 3);
}

TEST(ToolElements_GradientEditorPicksColorInOneEdit) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    REQUIRE(bench.Send(PointerEventType::Down, {106.5f, 8}, input::MouseButton::Left, 2));
    REQUIRE(bench.Send(PointerEventType::Up, {106.5f, 8}));
    REQUIRE(bench.editor->Picker() != nullptr);
    CHECK(bench.editor->Picker()->InitialColor() == LinearColor(0, 1, 0, 1));
    // 바꾸지 않고 확인하면 편집이 아니다.
    bench.editor->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.editor->Picker() == nullptr && bench.log.begun == 0);

    // 막대를 여러 번 바꿔도 닫을 때까지 한 묶음이다.
    REQUIRE(bench.editor->OpenColorPicker());
    REQUIRE(bench.Paint());
    REQUIRE(bench.editor->Picker() != nullptr);
    const auto pick = [&bench](StringView hex) noexcept {
        EditableText& text = bench.editor->Picker()->HexBox()->Editor();
        if (!bench.app.SetFocus(0, text, FocusCause::Pointer)) {
            return false;
        }

        text.SelectAllText();
        for (usize i = 0; i < hex.ByteCount(); ++i) {
            if (!bench.app.RouteKey(0,
                                    input::InputEvent::Text(static_cast<uint8>(hex.Data()[i])))) {
                return false;
            }
        }

        return bench.Tap(input::Key::Enter);
    };
    REQUIRE(pick("0000FF") && pick("FF0000"));
    CHECK(bench.log.open && bench.log.begun == 1);
    CHECK(bench.curves[0].Keys()[1].value == 1.0f);
    auto busy = bench.editor->AddStop(GradientStopKind::Color, 0.25);
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    bench.editor->Picker()->Cancel();
    REQUIRE(bench.Paint());
    CHECK(bench.curves[0].Keys()[1].value == 0.0f && bench.curves[1].Keys()[1].value == 1.0f);
    CHECK(bench.log.dropped == 1 && bench.log.kept == 0 && !bench.log.open);

    REQUIRE(bench.editor->OpenColorPicker());
    REQUIRE(bench.Paint());
    REQUIRE(pick("FF0000"));
    bench.editor->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.curves[0].Keys()[1].value == 1.0f);
    CHECK(bench.log.kept == 1 && !bench.log.open);
    bench.app.Shutdown();
}

TEST(ToolElements_GradientEditorIgnoresLateEditsOfAnotherStop) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    REQUIRE(bench.editor->Select(GradientStopKind::Color, 1));
    REQUIRE(bench.editor->OpenColorPicker());
    REQUIRE(bench.Paint());
    REQUIRE(bench.editor->Picker() != nullptr);
    // 창을 연 채 다른 정지점을 고르면, 늦게 확정한 색은 그 정지점에 써지지 않는다.
    REQUIRE(bench.editor->Select(GradientStopKind::Color, 2));
    EditableText& hex = bench.editor->Picker()->HexBox()->Editor();
    REQUIRE(bench.app.SetFocus(0, hex, FocusCause::Pointer));
    hex.SelectAllText();
    const StringView red("FF0000");
    for (usize i = 0; i < red.ByteCount(); ++i) {
        REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(red.Data()[i]))));
    }

    REQUIRE(bench.Tap(input::Key::Enter));
    CHECK(bench.curves[0].Keys()[2].value == 0.0f && bench.curves[2].Keys()[2].value == 1.0f);
    CHECK(bench.log.begun == 0);
    bench.app.Shutdown();
}

TEST(ToolElements_GradientEditorKeepsNoEditWhenDraggedBack) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    REQUIRE(bench.Send(PointerEventType::Down, {106.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {146.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Move, {106.5f, 8}));
    REQUIRE(bench.Send(PointerEventType::Up, {106.5f, 8}));
    CHECK(bench.Colors()[1].time == 0.5);
    CHECK(bench.log.begun == 1 && bench.log.dropped == 1 && bench.log.kept == 0);
}

TEST(ToolElements_GradientEditorSkipsHiddenStops) {
    GradientBench bench;
    REQUIRE(bench.AddColor(0, {1, 0, 0, 1}) && bench.AddColor(1.02, {0, 0, 1, 1}) && bench.Make());
    // 막대 밖이라 그리지 않은 정지점은 잡히지 않고, 끝에 새로 넣는다.
    REQUIRE(bench.Click({208, 8}));
    REQUIRE(bench.Colors().Size() == 3);
    CHECK(bench.Colors()[1].time == 1);
}

void CollectMenuRows(Element& element, Array<MenuRow*>& rows) noexcept {
    if (auto* row = ElementCast<MenuRow>(&element)) {
        CHECK(rows.TryPushBack(row));
        return;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        CollectMenuRows(*element.ChildAt(i), rows);
    }
}

TEST(ToolElements_GradientEditorMenus) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    Array<MenuRow*> rows(bench.allocator);
    REQUIRE(bench.Click({106.5f, 8}, input::MouseButton::Right));
    REQUIRE(bench.editor->ContextMenuContent() != nullptr);
    CollectMenuRows(*bench.editor->ContextMenuContent(), rows);
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0]->LabelText() == "Choose Color..." && rows[1]->LabelText() == "Remove Stop");
    REQUIRE(bench.Tap(input::Key::Escape));

    // 막대에서는 그리는 방식이다.
    REQUIRE(bench.Click({100, 37}, input::MouseButton::Right));
    REQUIRE(bench.editor->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectMenuRows(*bench.editor->ContextMenuContent(), rows);
    REQUIRE(rows.Size() == 1);
    const Geometry& row = rows[0]->GetGeometry();
    REQUIRE(bench.Click(row.render.Apply(row.size * 0.5f)));
    CHECK(bench.editor->IsSeparateOpacity());
    CHECK(bench.editor->ContextMenuContent() == nullptr);
    bench.app.Shutdown();
}

// 밖에서 더한 항목은 어느 메뉴에서든 끝에 온다.
TEST(ToolElements_GradientEditorMenuExtension) {
    GradientBench bench;
    bench.view.y = 300; // 제목까지 든 메뉴가 창 안에 다 들어간다
    REQUIRE(bench.MakeThree());
    int runs = 0;
    bench.editor->SetMenuExtension(MenuFill::CreateLambda([&runs](MenuBuilder& menu) noexcept {
        menu.BeginSection(Invariant("More"));
        menu.AddEntry(Invariant("Extra"),
                      {.execute = Delegate<void()>::CreateLambda([&runs]() noexcept { ++runs; })});
        return Result<void>::Success();
    }));
    Array<MenuRow*> rows(bench.allocator);
    REQUIRE(bench.Click({106.5f, 8}, input::MouseButton::Right));
    REQUIRE(bench.editor->ContextMenuContent() != nullptr);
    CollectMenuRows(*bench.editor->ContextMenuContent(), rows);
    REQUIRE(rows.Size() == 3);
    CHECK(rows[2]->LabelText() == "Extra");
    REQUIRE(bench.Tap(input::Key::Escape));

    REQUIRE(bench.Click({100, 37}, input::MouseButton::Right));
    REQUIRE(bench.editor->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectMenuRows(*bench.editor->ContextMenuContent(), rows);
    REQUIRE(rows.Size() == 2);
    const Geometry& row = rows[1]->GetGeometry();
    REQUIRE(bench.Click(row.render.Apply(row.size * 0.5f)));
    CHECK(runs == 1 && bench.editor->ContextMenuContent() == nullptr);

    bench.editor->SetMenuExtension({});
    REQUIRE(bench.Click({100, 37}, input::MouseButton::Right));
    REQUIRE(bench.editor->ContextMenuContent() != nullptr);
    rows.Clear();
    CollectMenuRows(*bench.editor->ContextMenuContent(), rows);
    CHECK(rows.Size() == 1);
    bench.app.Shutdown();
}

// 정지점은 제 줄에서만 잡힌다. 보이는 시간 밖의 것은 없는 것이다.
TEST(ToolElements_GradientEditorFindsStops) {
    GradientBench bench;
    REQUIRE(bench.MakeThree());
    REQUIRE(bench.Colors().Size() == 3);
    const Vec2 middle = bench.editor->StopPosition(bench.Colors()[1]);
    CHECK(bench.editor->IsStopAt(middle));
    CHECK(!bench.editor->IsStopAt({middle.x + 40, middle.y}));
    CHECK(!bench.editor->IsStopAt({middle.x, 37}));
    CHECK(!bench.editor->IsStopAt({-50, middle.y}));
    REQUIRE(bench.editor->SetTimeRange({0.6, 1}));
    REQUIRE(bench.Paint());
    CHECK(!bench.editor->IsStopAt(bench.editor->StopPosition(bench.Colors()[1])));
    bench.app.Shutdown();
}

TEST(ToolElements_GradientEditorChecksArguments) {
    GradientBench bench;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    GradientEditor editor(bench.allocator, shaper.Value(), Platform{});
    auto early = editor.SetSources({&bench.red, &bench.green, &bench.blue});
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    auto empty = editor.Initialize({.time = {1, 1}});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    REQUIRE(editor.Initialize({.showStops = false}));
    auto again = editor.Initialize({});
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    auto partial = editor.SetSources({&bench.red, &bench.green});
    CHECK(!partial && partial.Error() == ErrorCode::InvalidArgument);
    REQUIRE(editor.SetSources({&bench.red, &bench.green, &bench.blue}));
    CHECK(!editor.SupportsKeyboardFocus());
    CHECK(!editor.SetTimeRange({2, 1}));
    REQUIRE(editor.SetTimeRange({0, 2}));
    auto none = editor.Select(GradientStopKind::Color, 0);
    CHECK(!none && none.Error() == ErrorCode::NotFound);
    auto unsupported = editor.AddStop(GradientStopKind::Opacity, 0);
    CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
    auto picker = editor.OpenColorPicker();
    CHECK(!picker && picker.Error() == ErrorCode::Unsupported);
    REQUIRE(editor.SetSources({}));
}

} // namespace gradient_editor_tests_file

} // namespace rocks::ui
