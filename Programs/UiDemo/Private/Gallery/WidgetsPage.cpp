#include "WidgetsPage.h"

#include "../DemoLog.h"

#include <UiWindowHost/Text/FontTextShaper.h>
#include "ColorRows.h"
#include "NumericInputRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Controls/ActivityIndicator.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/Image.h>
#include <UiRemoteImage/RemoteImagePresenter.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Controls/InputKeySelector.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Controls/RadialSlider.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <ToolElements/Controls/Timeline.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Window/WindowAttention.h>

namespace rocks::ui::gallery {

namespace {

// "Request Attention"을 누른 뒤 작업 표시줄 주의까지 기다리는 초다(그 사이 다른 창을 앞으로 둔다).
constexpr double WindowAttentionDelaySeconds = 3.0;

// UE 갤러리 콤보 항목이다(ConstructWidgetGallery 724–737행).
constexpr const char* ComboItems[] = {
    "Option A One",    "Option A Two",    "Option A Three",    "Option A Four",    "Option A Five",
    "Option A Six",    "Option A Seven",  "Option A Eight",    "Option A Nine",    "Option A Ten",
    "Option A Eleven", "Option A Twelve", "Option A Thirteen", "Option A Fourteen"};
constexpr usize ComboItemCount = sizeof(ComboItems) / sizeof(ComboItems[0]);

// 너비가 내용에서 나오지 않는 위젯의 갤러리 크기다(UE 갤러리 행 높이에 맞춘 값).
constexpr Vec2 BarSize{200, 20};
constexpr Vec2 RadialSize{64, 64};
constexpr Vec2 TimelineSize{240, 36};
constexpr Vec2 HorizontalScrollSize{200, 12};
constexpr Vec2 VerticalScrollSize{12, 64};
constexpr Vec2 ImageSize{48, 48};
constexpr StringView SampleImageUrl =
    "https://images-assets.nasa.gov/image/as17-148-22727/as17-148-22727~small.jpg";
constexpr Vec2 SpacerSize{40, 1};
// UE 체크 상자 행의 상자 사이 여백이다(1037–1041행 Padding 8).
constexpr float CheckBoxSpacing = 8;
// 제자리 이름 편집 견본의 이름 길이 상한이다(넘으면 상자 오류).
constexpr usize InlineSampleMaximumLength = 16;
constexpr float ProgressValue = 0.5f;
constexpr float SliderValue = 0.5f;
constexpr float ScrollThumb = 0.3f;
constexpr float ImageRadius = 6;
// 편집 텍스트 견본 폭과 여러 줄 견본 크기다(UE 갤러리 SBox MinDesiredWidth 200·MinDesiredHeight
// 48 — SStarshipGallery.cpp 1386·1398행). 여러 줄 상자는 스크롤 막대가 보이게 조금 더 높다.
constexpr float EditWidth = 200;
constexpr Vec2 MultiLineSize{200, 48};
constexpr Vec2 MultiLineBoxSize{200, 64};
// 여러 줄 상자 견본의 줄 수다(보이는 높이를 넘어 스크롤 막대가 생긴다).
constexpr int32 MultiLineSampleLines = 12;
// 값 레이블 처음 글자다.
constexpr StringView ValueIdle = "Value: (type in the box)";

// 위젯이 정한 문구를 레이블에 묶는 콜백이다(InputKeySelector caption — 창 언어를 따른다).
// 레이블이 사라져도 매달리지 않게 약한 참조로 잡는다. 셰이퍼를 만들지 못하면 콜백이 그 오류를
// 돌려준다(Construct가 실패를 알린다).
Delegate<Result<void>(const Text&)> Caption(GalleryContext& context,
                                            const SharedPtr<TextLabel>& label) noexcept {
    auto made =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    SharedPtr<TextShaper> shaper;
    ErrorCode madeError = ErrorCode::None;
    if (made) {
        shaper = made.Value();
    } else {
        madeError = made.Error();
    }

    return Delegate<Result<void>(const Text&)>::CreateLambda(
        [shaper = Move(shaper), madeError,
         target = WeakPtr<TextLabel>(label)](const Text& value) noexcept -> Result<void> {
            if (!shaper) {
                return Result<void>::Failure(madeError);
            }

            auto locked = target.Lock();
            return locked ? locked->BindText(value, shaper, NormalFont) : Result<void>::Success();
        });
}

template <typename T>
Result<SharedPtr<Element>> AsElement(Result<SharedPtr<T>>&& made) noexcept;

// content의 폭만 정한다(높이는 내용 — UE SBox WidthOverride).
Result<SharedPtr<Element>> Wide(GalleryContext& context, const SharedPtr<Element>& content,
                                float width) noexcept {
    auto box = SharedPtr<SizeBox>::TryMake(context.allocator, context.allocator);
    if (!box) {
        return Result<SharedPtr<Element>>::Failure(box.Error());
    }

    auto result = box.Value()->SetWidthOverride(width);
    if (result) {
        result = box.Value()->TryAddChild(content);
    }

    return result ? Result<SharedPtr<Element>>::Success(box.Value())
                  : Result<SharedPtr<Element>>::Failure(result.Error());
}

// 편집기의 클립보드는 창 세션의 것이다.
Platform DesktopPlatform() noexcept {
    return Platform{.readClipboardText = &platform::ReadClipboardText,
                    .writeClipboardText = &platform::WriteClipboardText};
}

// 힌트 글자를 붙인다.
Result<void> SetHint(EditableText& editor, StringView hint) noexcept {
    return editor.SetHintText(Text::FromValue(hint));
}

// 상자를 만들어 text로 시작한다.
Result<SharedPtr<EditableTextBox>> MakeBox(GalleryContext& context,
                                           const SharedPtr<TextShaper>& shaper, StringView text,
                                           bool multiline) noexcept {
    auto box = SharedPtr<EditableTextBox>::TryMake(context.allocator, context.allocator, shaper,
                                                   DesktopPlatform(), multiline);
    if (!box) {
        return box;
    }

    auto ready = box.Value()->Initialize(text, NormalFontSize);
    if (!ready) {
        return Result<SharedPtr<EditableTextBox>>::Failure(ready.Error());
    }

    return box;
}

Result<WebImageSamples> AddWebImageRows(GalleryContext& context, GalleryGrid& rows) noexcept {
    using Return = Result<WebImageSamples>;
    Allocator& allocator = context.allocator;
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (!shaper) {
        return Return::Failure(shaper.Error());
    }

    auto url = MakeBox(context, shaper.Value(), SampleImageUrl, false);
    auto load = MakeTextButton(context, "Load");
    auto clear = MakeTextButton(context, "Clear Cache");
    auto image = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    auto custom = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    auto status = MakeText(context, "");
    if (const auto error = FirstError(url, load, clear, image, custom, status);
        error != ErrorCode::None) {
        return Return::Failure(error);
    }

    Brush checker;
    checker.resource = context.textures.Checker();
    const auto& colors = DefaultThemeColors();
    const Brush failure = Brush::Vector(VectorImageKey::FromPath("Common/BrokenImage"), {32, 32},
                                        colors.Get(ThemeSlot::Error));
    auto brushes = custom.Value()->SetPlaceholderBrushes(checker, failure);
    auto hint = SetHint(url.Value()->Editor(), "PNG or JPEG URL");
    auto field = Wide(context, url.Value(), EditWidth);
    if (const auto error = FirstError(brushes, hint, field); error != ErrorCode::None) {
        return Return::Failure(error);
    }

    const SharedPtr<Element> controls[] = {field.Value(), load.Value(), clear.Value(),
                                           image.Value(), status.Value()};
    rows.AddRow("Web Image", "Load NASA's Blue Marble or enter an image URL", controls);
    rows.AddRow("Web Image Loading Brush", "Checkerboard placeholder for the same request",
                custom.Value());
    return Return::Success({Move(url.Value()), Move(load.Value()), Move(clear.Value()),
                            Move(image.Value()), Move(custom.Value()), Move(status.Value())});
}

// 값 레이블에 "prefix: value"를 보인다.
void ShowValue(GalleryContext& context, const WeakPtr<TextLabel>& target, StringView prefix,
               StringView value) noexcept {
    auto label = target.Lock();
    StringBuilder<> line(context.allocator);
    if (label && line.TryAppend(prefix) && line.TryAppend(": ") && line.TryAppend(value)) {
        (void)context.text.SetText(*label, line.View(), NormalFont);
    }
}

// 확정 사유 이름이다(값 레이블).
StringView CommitPrefix(TextCommitReason reason) noexcept {
    return reason == TextCommitReason::Enter ? StringView("Committed (Enter)")
                                             : StringView("Committed (focus lost)");
}

// 레이블이 붙은 체크 상자를 활성 앱 스타일의 styleName 항목(없으면 fallback())으로 만든다(밀도·
// 테마를 바꾸면 다시 찾는다 — Docs/Design/UiToolkit 42.7절 UWS5).
Result<SharedPtr<CheckBox>> MakeStyledCheckBox(GalleryContext& context, StringView styleName,
                                               CheckBoxStyleSource fallback, CheckState state,
                                               StringView label) noexcept {
    auto check = SharedPtr<CheckBox>::TryMake(context.allocator, context.allocator);
    if (!check) {
        return check;
    }

    auto result = check.Value()->SetThemeCheckBoxStyle(styleName, fallback);
    if (result) {
        result = check.Value()->SetState(state);
    }

    if (result && !label.IsEmpty()) {
        auto text = MakeText(context, label);
        result =
            text ? check.Value()->TryAddChild(text.Value()) : Result<void>::Failure(text.Error());
    }

    if (!result) {
        return Result<SharedPtr<CheckBox>>::Failure(result.Error());
    }

    return check;
}

// 체크 상자 형식 행이다(23.3절 — UE "ToggleButtonCheckbox"·"ToggleButtonCheckboxAlt"·
// "TransparentCheckBox"·"RadioButton"). 라디오 셋은 묶음 하나다(하나를 체크하면 나머지를 푼다 —
// UE처럼 호출자가 묶는다).
void AddCheckTypeRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                      CheckSamples& samples) noexcept {
    auto toggle = MakeStyledCheckBox(context, ToggleButtonCheckBoxStyleName,
                                     DefaultToggleButtonCheckBoxStyle, CheckState::Checked, "On");
    auto toggleOff =
        MakeStyledCheckBox(context, ToggleButtonCheckBoxStyleName, DefaultToggleButtonCheckBoxStyle,
                           CheckState::Unchecked, "Off");
    auto alt = MakeStyledCheckBox(context, ToggleButtonCheckBoxAltStyleName,
                                  DefaultToggleButtonCheckBoxAltStyle, CheckState::Checked, "On");
    auto altOff =
        MakeStyledCheckBox(context, ToggleButtonCheckBoxAltStyleName,
                           DefaultToggleButtonCheckBoxAltStyle, CheckState::Unchecked, "Off");
    auto transparent =
        MakeStyledCheckBox(context, TransparentCheckBoxStyleName, DefaultTransparentCheckBoxStyle,
                           CheckState::Checked, "Transparent");
    if (!status.Take(toggle, "Toggle Button") || !status.Take(toggleOff) || !status.Take(alt) ||
        !status.Take(altOff) || !status.Take(transparent)) {
        return;
    }

    const SharedPtr<Element> toggles[] = {toggle.Value(), toggleOff.Value()};
    rows.AddRow("Toggle Button", "CheckBox + DefaultToggleButtonCheckBoxStyle()", toggles);
    const SharedPtr<Element> alts[] = {alt.Value(), altOff.Value()};
    rows.AddRow("Toggle Button (alt)", "CheckBox + DefaultToggleButtonCheckBoxAltStyle()", alts);
    rows.AddRow("Transparent Check Box", "CheckBox + DefaultTransparentCheckBoxStyle()",
                transparent.Value());
    samples.toggle = toggle.Value();
    constexpr const char* RadioLabels[RadioSampleCount] = {"One", "Two", "Three"};
    SharedPtr<Element> radios[RadioSampleCount];
    for (usize i = 0; i < RadioSampleCount; ++i) {
        auto radio = MakeStyledCheckBox(context, RadioButtonStyleName, DefaultRadioButtonStyle,
                                        i == 0 ? CheckState::Checked : CheckState::Unchecked,
                                        RadioLabels[i]);
        if (!status.Take(radio, "Radio Button")) {
            return;
        }

        samples.radios[i] = radio.Value();
        radios[i] = radio.Value();
    }

    // 묶음: 하나를 체크하면 나머지를 푼다. 체크된 것을 다시 누르면 그대로 둔다(라디오 관례). 묶음은
    // 공유 객체 하나로 잡고(delegate 안 저장 크기), 견본은 약한 참조다.
    struct RadioGroup {
        WeakPtr<CheckBox> members[RadioSampleCount];
    };

    auto group = SharedPtr<RadioGroup>::TryMake(context.allocator);
    if (!status.Take(group, "Radio Button group")) {
        return;
    }

    for (usize i = 0; i < RadioSampleCount; ++i) {
        group.Value()->members[i] = WeakPtr<CheckBox>(samples.radios[i]);
    }

    for (usize i = 0; i < RadioSampleCount; ++i) {
        samples.radios[i]->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
            [shared = group.Value(), i](CheckState) noexcept {
                for (usize j = 0; j < RadioSampleCount; ++j) {
                    if (auto member = shared->members[j].Lock()) {
                        (void)member->SetState(j == i ? CheckState::Checked
                                                      : CheckState::Unchecked);
                    }
                }
            }));
    }

    rows.AddRow("Radio Button", "CheckBox + DefaultRadioButtonStyle()", radios);
}

// "Text Input" 묶음(UE 갤러리 1365–1405행 — SEditableText·SEditableTextBox·여러 줄)과 Rocks가 더한
// 읽기 전용·비밀번호·오류·값 레이블 행이다(22.9절).
void AddTextInputRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                      TextInputSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (!status.Take(made, "Text Input shaper")) {
        return;
    }

    const SharedPtr<TextShaper> shaper = made.Value();
    const auto one = [&](StringView name, StringView usage,
                         Result<SharedPtr<Element>> widget) noexcept {
        if (status.Take(widget, name)) {
            rows.AddRow(name, usage, widget.Value());
        }
    };

    // 바탕 없는 편집기(UE SEditableText).
    {
        auto editor = SharedPtr<EditableText>::TryMake(allocator, allocator, shaper,
                                                       DesktopPlatform(), false);
        if (status.Take(editor)) {
            auto ready = editor.Value()->Initialize({}, NormalFontSize);
            if (ready) {
                ready = SetHint(*editor.Value(), "This is editable text");
            }

            if (status.Take(ready, "Editable Text")) {
                one("Editable Text", "EditableText + SetHintText",
                    Wide(context, editor.Value(), EditWidth));
            }
        }
    }

    // 힌트 상자와 값 레이블(바뀐 값·확정 사유).
    {
        auto box = MakeBox(context, shaper, {}, false);
        auto value = MakeText(context, ValueIdle, NormalFont, ColorRef::Specified(LabelColor));
        if (status.Take(box) && status.Take(value)) {
            EditableText& editor = box.Value()->Editor();
            auto ready = SetHint(editor, "This is an editable text box");
            const WeakPtr<TextLabel> target(value.Value());
            GalleryContext* owner = &context;
            editor.SetOnTextChanged(
                Delegate<void(StringView)>::CreateLambda([owner, target](StringView text) noexcept {
                    ShowValue(*owner, target, "Changed", text);
                }));
            editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
                [owner, target](StringView text, TextCommitReason reason) noexcept {
                    ShowValue(*owner, target, CommitPrefix(reason), text);
                }));
            auto wide = Wide(context, box.Value(), EditWidth);
            if (status.Take(ready, "Editable Text Box") && status.Take(wide)) {
                const SharedPtr<Element> parts[] = {wide.Value(), value.Value()};
                rows.AddRow("Editable Text Box", "EditableTextBox + SetOnTextChanged / Committed",
                            parts);
                samples.box = box.Value();
                samples.value = value.Value();
            }
        }
    }

    // 읽기 전용(UE ReadOnly 바탕 Header)·비밀번호.
    {
        auto readOnly = MakeBox(context, shaper, "Read only text", false);
        auto password = MakeBox(context, shaper, "secret", false);
        if (status.Take(readOnly) && status.Take(password)) {
            readOnly.Value()->Editor().SetReadOnly(true);
            auto masked = password.Value()->Editor().SetPassword(true);
            if (status.Take(masked, "Password")) {
                one("Editable Text Box (read only)", "EditableText::SetReadOnly",
                    Wide(context, readOnly.Value(), EditWidth));
                one("Editable Text Box (password)", "EditableText::SetPassword",
                    Wide(context, password.Value(), EditWidth));
            }
        }
    }

    // 오류 표지와 팝업(UE SPopupErrorText — 22.6절).
    {
        auto box = MakeBox(context, shaper, "Untitled", false);
        const Text message = Loc("Gallery.Widgets.NameInUse", "Name is already in use");
        if (status.Take(box)) {
            box.Value()->SetAutoOpenErrorPopup(false);
            auto set = box.Value()->SetError(message);
            if (status.Take(set, "Editable Text Box (error)")) {
                one("Editable Text Box (error)", "EditableTextBox::SetError",
                    Wide(context, box.Value(), EditWidth));
                samples.error = box.Value();
            }
        }
    }

    // 검색 상자(UE SSearchBox — 26.6절): 돋보기·X, 늦춘 바뀜, 결과 이동("2 / 5").
    {
        auto search =
            SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper, DesktopPlatform());
        if (status.Take(search)) {
            auto ready = search.Value()->Initialize({.fontSize = NormalFontSize});
            if (status.Take(ready, "Search Box")) {
                one("Search Box", "SearchBox", Wide(context, search.Value(), EditWidth));
            }
        }

        auto results =
            SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper, DesktopPlatform());
        if (status.Take(results)) {
            auto ready =
                results.Value()->Initialize({.text = "button", .fontSize = NormalFontSize});
            if (status.Take(ready, "Search Box (results)")) {
                results.Value()->SetSearchResult(SearchResultInfo{2, 5});
                one("Search Box (results)", "SearchBox::SetSearchResult",
                    Wide(context, results.Value(), EditWidth));
            }
        }
    }

    // 경로 표시(UE SBreadcrumbTrail — 26.7절): 누르면 그 뒤 조각을 버리고, 다시 채우기 버튼 대신
    // 조각을 다시 넣는다.
    {
        auto trail = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper);
        if (status.Take(trail)) {
            Breadcrumb& crumbs = *trail.Value();
            auto ready = crumbs.Initialize(NormalFontSize);
            constexpr StringView Parts[] = {"All", "Content", "Characters", "Mannequin"};
            for (usize i = 0; ready && i < sizeof(Parts) / sizeof(Parts[0]); ++i) {
                ready = crumbs.PushCrumb(Parts[i], i);
            }

            // 누른 뒤 조각이 줄면 다시 채운다(견본이 늘 넷을 보이게).
            Breadcrumb* target = trail.Value().Get();
            crumbs.SetOnCrumbClicked(Delegate<void(uint64)>::CreateLambda([target](
                                                                              uint64) noexcept {
                constexpr StringView Refill[] = {"All", "Content", "Characters", "Mannequin"};
                for (usize i = target->CrumbCount(); i < sizeof(Refill) / sizeof(Refill[0]); ++i) {
                    if (!target->PushCrumb(Refill[i], i)) {
                        break;
                    }
                }
            }));
            if (status.Take(ready, "Breadcrumb")) {
                one("Breadcrumb", "Breadcrumb", Wide(context, trail.Value(), EditWidth));
            }
        }
    }

    // 제자리 이름 편집(UE SInlineEditableTextBlock — 26.8절): 누르면 초점, 다시 누르거나 F2면 편집,
    // Enter 확정·Esc 취소, 16자 넘으면 오류.
    {
        auto rename =
            SharedPtr<InlineEditableText>::TryMake(allocator, allocator, shaper, DesktopPlatform());
        if (status.Take(rename)) {
            InlineEditableText* target = rename.Value().Get();
            auto ready = target->Initialize(
                {.text = "PointLight",
                 .fontSize = NormalFontSize,
                 .maximumLength = InlineSampleMaximumLength,
                 .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
                     [target](StringView text, TextCommitReason reason) noexcept {
                         // 견본 모델은 이름을 그대로 받는다(취소는 원래 이름).
                         if (reason != TextCommitReason::Cleared) {
                             (void)target->SetText(text);
                         }
                     })});
            if (status.Take(ready, "Inline Editable Text")) {
                one("Inline Editable Text", "InlineEditableText",
                    Wide(context, rename.Value(), EditWidth));
            }
        }
    }

    // 여러 줄(UE SMultiLineEditableText·Box): 힌트 편집기와 넘치는 긴 글 상자(스크롤 막대).
    {
        auto editor =
            SharedPtr<EditableText>::TryMake(allocator, allocator, shaper, DesktopPlatform(), true);
        StringBuilder<> lines(allocator);
        bool written = true;
        for (int32 i = 1; i <= MultiLineSampleLines && written; ++i) {
            written = lines.TryAppend(i == 1 ? StringView("Line 1") : StringView("\nLine ")) &&
                      (i == 1 || lines.TryAppendFormat("{}", i));
        }

        auto box = MakeBox(context, shaper, written ? lines.View() : StringView{}, true);
        if (status.Take(editor) && status.Take(box)) {
            auto ready = editor.Value()->Initialize({}, NormalFontSize);
            if (ready) {
                ready = SetHint(*editor.Value(), "This is multi-line\neditable text");
            }

            if (status.Take(ready, "Multi-Line Editable Text")) {
                one("Multi-Line Editable Text", "EditableText (multiline)",
                    Sized(context, editor.Value(), MultiLineSize));
                one("Multi-Line Editable Text Box", "EditableTextBox (multiline) + ScrollBar",
                    Sized(context, box.Value(), MultiLineBoxSize));
                samples.multiLine = box.Value();
            }
        }
    }
}

// 제목·단축키·설명 툴팁이다(ToolTip 표준 API — 모든 툴팁과 같은 DefaultToolTipStyle).
Result<SharedPtr<Element>> MakeContentToolTip(GalleryContext& context) noexcept {
    const ToolTipStyle& style = DefaultToolTipStyle();
    auto title = MakeText(context, "Save Current Level", style.title.font);
    auto keys = MakeText(context, "Ctrl+S", style.shortcut.font);
    auto description =
        MakeText(context, "Saves the level that is open in the viewport.", style.description.font);
    auto tip = SharedPtr<ToolTip>::TryMake(context.allocator, context.allocator);
    if (const ErrorCode error = FirstError(title, keys, description, tip);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto built = tip.Value()->Construct(
        {.title = title.Value(), .shortcut = keys.Value(), .description = description.Value()});
    return built ? Result<SharedPtr<Element>>::Success(tip.Value())
                 : Result<SharedPtr<Element>>::Failure(built.Error());
}

template <typename T>
Result<SharedPtr<Element>> AsElement(Result<SharedPtr<T>>&& made) noexcept {
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(made.Value());
}

} // namespace

Result<WidgetsPage> BuildWidgetsPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    // 인라인 색 선택기(637)가 넓어 묶음 둘이 창(1240)에 들지 않는다 — 한 묶음으로 세로로 둔다.
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    if (!grid) {
        return Result<WidgetsPage>::Failure(grid.Error());
    }

    GalleryGrid& rows = *grid.Value();
    BuildStatus status;
    const auto one = [&](StringView name, StringView usage,
                         Result<SharedPtr<Element>> widget) noexcept {
        if (status.Take(widget, name)) {
            rows.AddRow(name, usage, widget.Value());
        }
    };

    // 버튼(UE 824–948행).
    one("Primary Button", "Button + PrimaryButtonStyle()",
        AsElement(MakeTextButton(context, "Label", PrimaryButtonStyleName, PrimaryButtonStyle)));
    one("Default/Secondary Button", "Button + DefaultButtonStyle()",
        AsElement(MakeTextButton(context, "Label")));
    one("Simple Button", "Button + SimpleButtonStyle()",
        AsElement(MakeTextButton(context, "Label", SimpleButtonStyleName, SimpleButtonStyle)));

    // 체크 상자(UE 1030–1062행): 레이블 없는 상자 넷(해제·해제·체크·미정), 그리고 레이블 붙은 변형.
    {
        auto a = MakeCheckBox(context, CheckState::Unchecked, {});
        auto b = MakeCheckBox(context, CheckState::Unchecked, {});
        auto c = MakeCheckBox(context, CheckState::Checked, {});
        auto d = MakeCheckBox(context, CheckState::Indeterminate, {});
        if (status.Take(a) && status.Take(b) && status.Take(c) && status.Take(d)) {
            const SharedPtr<Element> checks[] = {a.Value(), b.Value(), c.Value(), d.Value()};
            rows.AddRow("Check Box", "CheckBox + DefaultCheckBoxStyle()", checks, CheckBoxSpacing);
        }

        auto labeled = MakeCheckBox(context, CheckState::Checked, "Label");
        one("Check Box (label)", "CheckBox + TextLabel", Move(labeled));
    }

    // 체크 상자 형식(토글·라디오 — 23.3절).
    CheckSamples checks;
    AddCheckTypeRows(context, rows, status, checks);

    // 콤보 상자(UE 1095–1120행): 고른 항목을 옆 레이블에 보인다.
    SharedPtr<ComboBox> comboSample;
    {
        auto combo = SharedPtr<ComboBox>::TryMake(allocator, allocator);
        auto chosen = MakeText(context, ComboItems[0]);
        if (status.Take(combo) && status.Take(chosen)) {
            auto built = combo.Value()->Construct(
                {.count = ComboItemCount,
                 .selected = 0,
                 .makeOption = ComboBox::MakeOption::CreateLambda(
                     [target = &context](usize index, bool) noexcept -> Result<SharedPtr<Element>> {
                         return AsElement(MakeText(*target, ComboItems[index]));
                     }),
                 .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                     [target = &context, label = WeakPtr<TextLabel>(chosen.Value())](
                         int32 index, SelectionCause) noexcept {
                         auto locked = label.Lock();
                         if (locked && index >= 0 && static_cast<usize>(index) < ComboItemCount) {
                             (void)target->text.SetText(*locked, ComboItems[index], NormalFont);
                         }
                     })});
            if (status.Take(built)) {
                comboSample = combo.Value();
                const SharedPtr<Element> parts[] = {combo.Value(), chosen.Value()};
                rows.AddRow("Combo Box", "ComboBox + DefaultComboBoxStyle()", parts);
            }
        }
    }

    // 테두리 없는 콤보(UE "SimpleComboBox" — 23.2절).
    {
        auto combo = SharedPtr<ComboBox>::TryMake(allocator, allocator);
        if (status.Take(combo)) {
            auto built = combo.Value()->Construct(
                {.count = ComboItemCount,
                 .selected = 0,
                 .makeOption = ComboBox::MakeOption::CreateLambda(
                     [target = &context](usize index, bool) noexcept -> Result<SharedPtr<Element>> {
                         return AsElement(MakeText(*target, ComboItems[index]));
                     })});
            if (built) {
                built = combo.Value()->SetThemeComboStyle(SimpleComboBoxStyleName,
                                                          DefaultSimpleComboBoxStyle);
            }

            if (status.Take(built)) {
                one("Simple Combo Box", "ComboBox + DefaultSimpleComboBoxStyle()",
                    Result<SharedPtr<Element>>::Success(combo.Value()));
            }
        }
    }

    // throbber(UE 1164행)·진행 막대(1194–1215행, marquee 1432행).
    {
        auto throbber = SharedPtr<ActivityIndicator>::TryMake(allocator, allocator, true);
        auto progress = SharedPtr<ProgressBar>::TryMake(allocator, allocator);
        auto marquee = SharedPtr<ProgressBar>::TryMake(allocator, allocator);
        if (status.Take(throbber) && status.Take(progress) && status.Take(marquee)) {
            throbber.Value()->SetAnimating(true);
            auto set = progress.Value()->SetValue(ProgressValue);
            if (status.Take(set)) {
                marquee.Value()->SetMarquee(true);
                one("Activity Indicator", "ActivityIndicator",
                    Result<SharedPtr<Element>>::Success(throbber.Value()));
                one("Progress Bar", "ProgressBar", Sized(context, progress.Value(), BarSize));
                one("Progress Bar (marquee)", "ProgressBar::SetMarquee",
                    Sized(context, marquee.Value(), BarSize));
            }
        }
    }

    // 슬라이더(UE 1258–1288행): 기본·손잡이 들여쓰기 없음.
    {
        auto slider = SharedPtr<Slider>::TryMake(allocator, allocator);
        auto flat = SharedPtr<Slider>::TryMake(allocator, allocator);
        if (status.Take(slider) && status.Take(flat)) {
            auto set = slider.Value()->SetValue(SliderValue);
            if (set) {
                set = flat.Value()->SetValue(SliderValue);
            }

            if (status.Take(set)) {
                flat.Value()->SetIndentHandle(false);
                one("Slider", "Slider", Sized(context, slider.Value(), BarSize));
                one("Slider (no indentation)", "Slider::SetIndentHandle(false)",
                    Sized(context, flat.Value(), BarSize));
            }
        }
    }

    // 간격(UE 1290행): 두 버튼 사이 고정 간격.
    {
        auto left = MakeTextButton(context, "Left");
        auto right = MakeTextButton(context, "Right");
        auto spacer = Sized(context, {}, SpacerSize);
        if (status.Take(left) && status.Take(right) && status.Take(spacer)) {
            const SharedPtr<Element> parts[] = {left.Value(), spacer.Value(), right.Value()};
            rows.AddRow("Spacer", "SizeBox (fixed size)", parts, 0);
        }
    }

    // 숫자 입력 묶음(UE 1313–1328행 자리 — 24.8절).
    NumericInputSamples numeric;
    AddNumericInputRows(context, rows, status, numeric);

    // 색 선택 묶음(25.12절 — UE 갤러리에 없음, 숫자 입력 다음).
    AddColorRows(context, rows, status);

    // 편집 텍스트(UE 순서 — 숫자 입력 다음, 1365행).
    TextInputSamples textInput;
    AddTextInputRows(context, rows, status, textInput);

    // UE 갤러리에 없는 Rocks 부품(16.4절 뒤쪽 행).
    {
        auto keys = SharedPtr<InputKeySelector>::TryMake(allocator, allocator);
        auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        if (status.Take(keys) && status.Take(label)) {
            auto built = keys.Value()->Construct({.selectedKey = KeyChord{input::Key::F},
                                                  .content = label.Value(),
                                                  .caption = Caption(context, label.Value())});
            if (status.Take(built)) {
                one("Input Key Selector", "InputKeySelector",
                    Result<SharedPtr<Element>>::Success(keys.Value()));
            }
        }
    }

    {
        auto radial = SharedPtr<RadialSlider>::TryMake(allocator, allocator);
        if (status.Take(radial)) {
            auto built = radial.Value()->Construct({.value = SliderValue});
            if (status.Take(built)) {
                one("Radial Slider", "RadialSlider", Sized(context, radial.Value(), RadialSize));
            }
        }
    }

    {
        auto timeline = SharedPtr<Timeline>::TryMake(allocator, allocator);
        if (status.Take(timeline)) {
            auto set = timeline.Value()->SetValue(SliderValue);
            if (status.Take(set)) {
                one("Timeline", "Timeline", Sized(context, timeline.Value(), TimelineSize));
            }
        }
    }

    {
        auto horizontal = SharedPtr<ScrollBar>::TryMake(allocator, allocator);
        auto vertical = SharedPtr<ScrollBar>::TryMake(allocator, allocator);
        if (status.Take(horizontal) && status.Take(vertical)) {
            auto built =
                horizontal.Value()->Construct({.thumbSize = ScrollThumb, .horizontal = true});
            if (built) {
                built = vertical.Value()->Construct({.thumbSize = ScrollThumb});
            }

            auto wide = Sized(context, horizontal.Value(), HorizontalScrollSize);
            auto tall = Sized(context, vertical.Value(), VerticalScrollSize);
            if (status.Take(built) && status.Take(wide) && status.Take(tall)) {
                const SharedPtr<Element> bars[] = {wide.Value(), tall.Value()};
                rows.AddRow("Scroll Bar", "ScrollBar", bars);
            }
        }
    }

    {
        auto image = SharedPtr<Image>::TryMake(allocator, allocator);
        if (status.Take(image)) {
            auto set = image.Value()->SetBrush(
                Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::AccentBlue), ImageRadius));
            if (status.Take(set)) {
                one("Image", "Image + Brush", Sized(context, image.Value(), ImageSize));
            }
        }
    }

    WebImageSamples webImage;
    if (context.remoteImages && status.Ok()) {
        auto samples = AddWebImageRows(context, rows);
        if (status.Take(samples)) {
            webImage = Move(samples.Value());
        }
    }

    // 에디터 기본 부품(31.8절)이다.
    EditorBasicsSamples editorBasics;
    AddEditorBasicsRows(context, rows, status, editorBasics);

    // 툴팁: 글자 툴팁과 제목·단축키·설명 툴팁(같은 테마색 둥근 바탕 — 9.1절 UW4t 정정).
    {
        auto plain = MakeTextButton(context, "Hover me");
        auto rich = MakeTextButton(context, "Rich tip");
        auto tipShaper =
            SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
        if (status.Take(plain) && status.Take(rich) && status.Take(tipShaper, "tool tip shaper")) {
            // 글자 툴팁은 공용 도우미(DefaultToolTipStyle)다.
            auto set =
                SetTextToolTip(*plain.Value(), context.allocator, tipShaper.Value(),
                               Loc("Gallery.Widgets.PlainTextToolTip", "Plain text tool tip"));
            if (status.Take(set)) {
                set = rich.Value()->SetToolTipFactory(
                    Element::ToolTipFactory::CreateLambda(
                        [target = &context]() noexcept -> Result<SharedPtr<Element>> {
                            return MakeContentToolTip(*target);
                        }),
                    Loc("Gallery.Widgets.SaveCurrentLevel", "Save Current Level"));
            }

            if (status.Take(set)) {
                const SharedPtr<Element> parts[] = {plain.Value(), rich.Value()};
                rows.AddRow("Tool Tip", "ToolTip + DefaultToolTipStyle()", parts);
            }
        }
    }

    // 창 주의(39.1절 — UE 갤러리 1438–1444행 "Window Flash Button"): 제목 막대 반짝임과, 3초 뒤
    // 작업 표시줄 주의(다른 창을 앞에 둔 사이 깜박이는지 사람이 본다).
    WindowFlashSamples windowFlash;
    {
        auto flash = MakeTextButton(context, "Window Flash");
        auto attention = MakeTextButton(context, "Request Attention");
        if (status.Take(flash) && status.Take(attention)) {
            Button* flashButton = flash.Value().Get();
            flashButton->SetOnClicked(Delegate<void()>::CreateLambda([flashButton]() noexcept {
                if (auto flashed = FlashWindow(*flashButton); !flashed) {
                    Log::Warning(LogUiDemo, "The window title bar could not flash: {Error}",
                                 ErrorCodeName(flashed.Error()));
                }
            }));
            Button* attentionButton = attention.Value().Get();
            auto pending = SharedPtr<SharedPtr<UiTimer>>::TryMake(context.allocator);
            if (status.Take(pending, "attention timer")) {
                attentionButton->SetOnClicked(Delegate<void()>::CreateLambda(
                    [attentionButton, pending = pending.Value()]() noexcept {
                        Application* app = Application::Find(*attentionButton);
                        const SharedPtr<Element> self =
                            attentionButton->Parent()
                                ? attentionButton->Parent()->FindChild(attentionButton)
                                : SharedPtr<Element>{};
                        if (!app || !self) {
                            Log::Warning(LogUiDemo, "The attention request has no window");
                            return;
                        }

                        auto timer = app->StartTimer(
                            self, WindowAttentionDelaySeconds,
                            // 타이머 토큰 칸은 약하게 잡는다(강하게 잡으면 토큰 ↔ 콜백 순환이라
                            // 콜백이 돌지 않고 단추가 사라지면 새어 나간다 — 칸은 단추 콜백이
                            // 쥔다).
                            Delegate<void()>::CreateLambda([attentionButton,
                                                            slot = WeakPtr<SharedPtr<UiTimer>>(
                                                                pending)]() noexcept {
                                if (auto drawn = DrawWindowAttention(
                                        *attentionButton, WindowAttentionRequest::UntilActivated);
                                    !drawn) {
                                    Log::Warning(LogUiDemo,
                                                 "The window could not draw attention: {Error}",
                                                 ErrorCodeName(drawn.Error()));
                                }

                                // 한 번만 — 콜백 안에서 자기 타이머를 놓는다.
                                if (auto held = slot.Lock()) {
                                    held->Reset();
                                }
                            }));
                        if (!timer) {
                            Log::Warning(LogUiDemo, "The attention timer could not start: {Error}",
                                         ErrorCodeName(timer.Error()));
                            return;
                        }

                        *pending = timer.Value();
                    }));
                const SharedPtr<Element> parts[] = {flash.Value(), attention.Value()};
                rows.AddRow("Window Flash", "FlashWindow / DrawWindowAttention", parts);
                windowFlash = {flash.Value(), attention.Value()};
            }
        }
    }

    if (!status.Ok()) {
        return Result<WidgetsPage>::Failure(status.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<WidgetsPage>::Failure(root.Error());
    }

    return Result<WidgetsPage>::Success({root.Value(), Move(grid.Value()), Move(textInput),
                                         Move(checks), Move(numeric), Move(comboSample),
                                         Move(editorBasics), Move(webImage), Move(windowFlash)});
}

} // namespace rocks::ui::gallery
