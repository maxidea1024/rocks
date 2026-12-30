#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/TextLayoutModel.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// 한국어 IME 조합 중 줄바꿈 장면이다(Docs/Design/UiToolkit 49.3절 UO2b — UV5). 실제 FontText(Roboto
// · NanumGothic)로 여러 줄 편집기에 한글을 조합해 soft wrap을 넘기고, 후보 창 경계(UE
// FTextInputMethodContext::GetTextBounds — 한 줄은 caret 사이, 여러 줄은 0부터 그린 폭, 세로는
// 시작 줄 위~끝 줄 아래 — 20.12절), 조합 밑줄 조건(UE SlateEditableTextLayout.cpp 2788–2797행 — 한
// hard line 안 + caret이 범위 안, soft line마다 밑줄), 확정 뒤 다시 줄바꿈을 본다.

namespace rocks::ui {

namespace editable_text_composition_wrap_file {

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* NanumPath =
    "Engine/Source/ThirdParty/TestFontNanumGothic/"
    "google-fonts-06bfe0d62a98/ofl/nanumgothic/NanumGothic-Regular.ttf";
constexpr float FontSize = 24.0f;
constexpr float WidthSlack = 1.0f;
constexpr float MeasureWidth = 100000.0f;
constexpr float AreaHeight = 400.0f;
constexpr uint32 EditUser = 0;
constexpr text::CodePointRange HangulRanges[] = {
    {0x1100, 0x11FF}, {0x3130, 0x318F}, {0xAC00, 0xD7A3}};
// 조합 점선 조각 크기다(1 px 점선 — EditableText CompositionUnderlineThickness).
constexpr Vec2 DashSize{1, 1};
// "가나다라"(UTF-16 4개, 12 byte) 뒤에 "마바사아"를 조합한다. 다섯 음절 폭이라 다섯째 음절 뒤
// (15 byte)에서 나뉜다.
constexpr StringView Committed = "가나다라";
constexpr char16_t Composing[] = {0xB9C8, 0xBC14, 0xC0AC, 0xC544};
constexpr uint32 CompositionBegin = 4;
constexpr uint32 CompositionLength = 4;
constexpr usize SecondLineByte = 15;

bool ReadFace(Allocator& allocator, const char* path,
              SharedPtr<const text::FontFaceData>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (!textlayouttest::ReadTestFile(path, bytes)) {
        return false;
    }

    auto data =
        text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
    if (!data) {
        return false;
    }

    out = Move(data.Value());
    return true;
}

struct Bench {
    Bench() noexcept = default;

    ~Bench() noexcept {
        app.Shutdown();
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    FontText font{allocator, renderer};
    Application app{allocator};
    SharedPtr<EditableText> editor;
    Geometry area;

    bool Build(StringView text) noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});
        SharedPtr<const text::FontFaceData> roboto;
        SharedPtr<const text::FontFaceData> nanum;
        if (!backend || !ReadFace(allocator, RobotoPath, roboto) ||
            !ReadFace(allocator, NanumPath, nanum)) {
            return false;
        }

        const text::CompositeTypefaceEntry regular[] = {
            {.name = "Regular", .face = {.data = Move(roboto)}}};
        const text::CompositeTypefaceEntry hangul[] = {
            {.name = "Regular", .face = {.data = Move(nanum)}}};
        const text::CompositeSubTypeface subTypefaces[] = {
            {.typeface = hangul, .ranges = HangulRanges}};
        if (!font.Initialize(Move(backend.Value()),
                             {.defaultTypeface = regular, .subTypefaces = subTypefaces})) {
            return false;
        }

        // 다섯 음절 폭이다.
        TextLabel probe(allocator);
        if (!font.SetText(probe, "가나다라마", FontStyle{.size = FontSize}) ||
            !probe.ArrangeForWidth(MeasureWidth) || probe.Layout().Lines().Size() != 1) {
            return false;
        }

        area = Geometry::Root({probe.Layout().Lines()[0].width + WidthSlack, AreaHeight}, {});
        auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
        if (!shaper) {
            return false;
        }

        auto made = SharedPtr<EditableText>::TryMake(allocator, allocator, shaper.Value(),
                                                     Platform{}, true);
        if (!made || !made.Value()->Initialize(text, FontSize) ||
            !made.Value()->Label().SetLayoutOptions(0, text::TextAlignment::Left, true)) {
            return false;
        }

        editor = made.Value();
        app.SetRoot(editor);
        return app.PrepareLayout(area, 1) && app.SetFocus(EditUser, editor);
    }

    // 조합 점선 조각이 놓인 서로 다른 y(soft line마다 하나)의 수다.
    usize UnderlinedRows() noexcept {
        PaintList list(allocator);
        if (!editor->OnPaint(list, 0)) {
            return 0;
        }

        Array<float> rows(allocator);
        for (const PaintBox& box : list.Boxes()) {
            if (box.geometry.size != DashSize) {
                continue;
            }

            bool seen = false;
            for (const float row : rows) {
                seen = seen || row == box.geometry.layout.ty;
            }

            if (!seen && !rows.TryPushBack(box.geometry.layout.ty)) {
                return 0;
            }
        }

        return rows.Size();
    }

    // 줄 index의 위·아래(창 좌표)다.
    Vec2 LineSpan(usize index) const noexcept {
        const text::TextLine& line = editor->Label().Layout().Lines()[index];
        const auto& render = editor->Label().GetGeometry().render;
        return {render.Apply({0, line.y}).y, render.Apply({0, line.y + line.height}).y};
    }
};

// soft wrap을 넘는 조합: 밑줄은 두 줄에, caret은 조합 끝(둘째 줄), 후보 경계는 여러 줄 규칙이다.
// 한 줄 안 범위는 두 caret 사이다. 확정하면 위젯 글자로 다시 줄을 나눈다.
TEST(UiWindowHost_CompositionAcrossSoftWrapUnderlinesEachLine) {
    Bench bench;
    REQUIRE(bench.Build(Committed));
    EditableText& editor = *bench.editor;
    editor.MoveCaret(Committed.ByteCount(), false);
    editor.BeginComposition();
    editor.SetText(CompositionBegin, 0, Composing);
    editor.UpdateCompositionRange(CompositionBegin, CompositionLength);
    editor.SetSelection(CompositionBegin + CompositionLength, 0);
    REQUIRE(bench.app.PrepareLayout(bench.area, 1));

    const Span<const text::TextLine> lines = editor.Label().Layout().Lines();
    REQUIRE(lines.Size() == 2);
    CHECK(lines[1].byteBegin == SecondLineByte);
    CHECK(bench.UnderlinedRows() == 2);

    // 여러 줄: x는 레이블 왼쪽부터 글의 그린 폭(UE GetDrawSize().X), 세로는 첫 줄 위부터 둘째 줄
    // 아래까지다.
    const Geometry& label = editor.Label().GetGeometry();
    const Vec2 left = label.render.Apply({0, 0});
    const Vec2 right = label.render.Apply({editor.Label().Layout().DrawWidth(), 0});
    CHECK(editor.Label().Layout().DrawWidth() < label.size.x);
    Box2<float> bounds;
    REQUIRE(editor.GetTextBounds(CompositionBegin, CompositionLength, bounds));
    CHECK(bounds.min.x == left.x && bounds.max.x == right.x);
    CHECK(bounds.min.y == bench.LineSpan(0).x && bounds.max.y == bench.LineSpan(1).y);

    // 한 줄 안("마" — 첫 줄 끝 음절): 두 caret 사이, 첫 줄 높이다.
    REQUIRE(editor.GetTextBounds(CompositionBegin, 1, bounds));
    const auto syllableLeft = editor.Label().CaretPosition(Committed.ByteCount(), false);
    REQUIRE(syllableLeft);
    CHECK(bounds.min.x == label.render.Apply(syllableLeft.Value()).x);
    CHECK(bounds.max.x > bounds.min.x && bounds.max.x <= right.x);
    CHECK(bounds.min.y == bench.LineSpan(0).x && bounds.max.y == bench.LineSpan(0).y);

    // caret은 조합 끝이라 둘째 줄에 선다.
    REQUIRE(editor.GetTextBounds(CompositionBegin + CompositionLength, 0, bounds));
    CHECK(bounds.min.y == bench.LineSpan(1).x);

    // 확정하면 위젯 글자가 바뀌고 같은 자리에서 다시 나뉜다.
    editor.EndComposition();
    CHECK(!editor.IsComposing());
    CHECK(editor.GetText() == "가나다라마바사아");
    REQUIRE(bench.app.PrepareLayout(bench.area, 1));
    REQUIRE(editor.Label().Layout().Lines().Size() == 2);
    CHECK(editor.Label().Layout().Lines()[1].byteBegin == SecondLineByte);
    CHECK(bench.UnderlinedRows() == 0);
}

// caret이 조합 범위 밖이면 밑줄을 긋지 않는다(UE bCursorInRange). 다시 안으로 오면 긋는다.
TEST(UiWindowHost_CompositionUnderlineNeedsTheCaretInRange) {
    Bench bench;
    REQUIRE(bench.Build(Committed));
    EditableText& editor = *bench.editor;
    editor.MoveCaret(Committed.ByteCount(), false);
    editor.BeginComposition();
    editor.SetText(CompositionBegin, 0, Composing);
    editor.UpdateCompositionRange(CompositionBegin, CompositionLength);
    editor.SetSelection(1, 0);
    REQUIRE(bench.app.PrepareLayout(bench.area, 1));
    CHECK(bench.UnderlinedRows() == 0);

    editor.SetSelection(CompositionBegin, 0);
    CHECK(bench.UnderlinedRows() > 0);
    editor.CancelComposition();
}

// hard line을 넘는 조합은 밑줄이 없다(UE: 조합은 한 hard line을 넘지 않는다). 한 hard line 안이면
// 긋는다. "가나\n다라"의 UTF-16 1–3은 '\n'을 넘고 3–4는 둘째 hard line 안이다.
TEST(UiWindowHost_CompositionAcrossHardLineHasNoUnderline) {
    Bench bench;
    REQUIRE(bench.Build("가나\n다라"));
    EditableText& editor = *bench.editor;
    editor.BeginComposition();
    editor.UpdateCompositionRange(1, 3);
    editor.SetSelection(4, 0);
    REQUIRE(bench.app.PrepareLayout(bench.area, 1));
    CHECK(bench.UnderlinedRows() == 0);

    editor.UpdateCompositionRange(3, 2);
    editor.SetSelection(5, 0);
    CHECK(bench.UnderlinedRows() == 1);
    editor.CancelComposition();
}

// 마지막 줄 끝에 친 공백은 줄바꿈 폭 밖으로 걸친다(줄을 넘기지 않는다). 스크롤 내용 폭은 공백까지
// 든 그리기 폭이라(UE GetSize = DrawWidth) 공백 뒤 caret도 스크롤로 보인다(리뷰 M2).
TEST(UiWindowHost_EditableCaretAfterHangingSpacesScrollsIntoView) {
    Bench bench;
    REQUIRE(bench.Build("가나다라마    "));
    EditableText& editor = *bench.editor;
    editor.MoveCaret(editor.GetText().ByteCount(), false);
    REQUIRE(bench.app.PrepareLayout(bench.area, 1));
    const text::TextLayoutModel& layout = editor.Label().Layout();
    REQUIRE(layout.Lines().Size() == 1);
    CHECK(layout.DrawWidth() > bench.area.size.x);

    constexpr uint32 TextLength = 9;
    Box2<float> caret;
    REQUIRE(editor.GetTextBounds(TextLength, 0, caret));
    const Geometry& area = editor.GetGeometry();
    const float left = area.render.Apply({0, 0}).x;
    const float right = area.render.Apply({area.size.x, 0}).x;
    CHECK(caret.min.x > left && caret.min.x <= right);
}

} // namespace editable_text_composition_wrap_file

} // namespace rocks::ui
