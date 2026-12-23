#include "GallerySelfTestCode.h"

#include "GallerySelfTestInput.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogGalleryCode{"UiDemo.SelfTest"};
// 큰 문서에서 한 번만 나오는 글과 그 줄이다(CodePage).
constexpr StringView LargeNeedle = "Value98765";
constexpr usize LargeNeedleLine = 98765;
// 진단이 있는 줄이다.
constexpr usize ErrorLine = 2;

bool CodeFailed(StringView step) noexcept {
    Log::Error(LogGalleryCode, "Code gallery self-test failed: {Step}", step);
    return false;
}

bool PressKey(Application& app, input::Key key) noexcept {
    return app.RouteKey(0, input::InputEvent::KeyDown(key)) &&
           app.RouteKey(0, input::InputEvent::KeyUp(key));
}

bool TypeText(Application& app, StringView text) noexcept {
    for (usize i = 0; i < text.ByteCount(); ++i) {
        const auto point = static_cast<char32_t>(text.Data()[i]);
        if (!app.RouteKey(0, input::InputEvent::Text(point))) {
            return false;
        }
    }

    return true;
}

} // namespace

bool VerifyGalleryCode(Application& app, DockManager& area, const CodePage& page,
                       const Geometry& viewport) noexcept {
    if (!page.editor || !page.diagnostics || !page.light || !page.large ||
        !area.ActivateTab(GalleryWindow::CodeTab) || !app.UpdatePaintCache(viewport, 1) ||
        !Reveal(app, *page.editor, viewport)) {
        return CodeFailed("the Code tab could not be shown");
    }

    CodeView& view = page.editor->View();
    const usize bytes = view.Document().Line(0).ByteCount();
    view.Select(CodeSelection::At({0, 0}));
    if (!app.SetFocus(0, view) || !TypeText(app, "ab") ||
        view.Document().Line(0).ByteCount() != bytes + 2 || !view.Undo() ||
        view.Document().Line(0).ByteCount() != bytes) {
        return CodeFailed("typing or undo did not work");
    }

    // 표지를 가리키면 툴팁이 생긴다.
    CodeView& broken = page.diagnostics->View();
    if (broken.Diagnostics().Size() != CodePage::DiagnosticCount ||
        !Reveal(app, *page.diagnostics, viewport)) {
        return CodeFailed("the diagnostics are missing");
    }

    const Vec2 marker{broken.Style().gutterGap + 1,
                      (static_cast<float>(ErrorLine) + 0.5f) * broken.LineHeight()};
    if (!app.RoutePointer({PointerEventType::Move, broken.GetGeometry().render.Apply(marker)}) ||
        !broken.MakeToolTip()) {
        return CodeFailed("the diagnostic has no tooltip");
    }

    CodeEditor& large = *page.large;
    if (large.View().Document().LineCount() != CodePage::LargeLineCount ||
        !Reveal(app, large, viewport) || !large.OpenFind(CodeFindMode::Find, 0) ||
        !TypeText(app, LargeNeedle) || !app.UpdatePaintCache(viewport, 1) ||
        large.View().Selection().caret.line != LargeNeedleLine || !large.View().CaretBox()) {
        return CodeFailed("the text was not found in the large document");
    }

    if (!PressKey(app, input::Key::Escape) || large.FindMode() != CodeFindMode::Closed) {
        return CodeFailed("Escape did not close the find bar");
    }

    large.View().Select(CodeSelection::At({0, 0}));
    (void)app.SetFocus(0, SharedPtr<Element>{});
    return static_cast<bool>(app.UpdatePaintCache(viewport, 1)) ||
           CodeFailed("the Code tab could not be drawn");
}

} // namespace rocks::ui::gallery
