#include "RichTextSection.h"

#include "GalleryButtonDecorator.h"

#include "../../DemoLog.h"
#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui::gallery {

namespace {

// 리치 텍스트 표 칸 여백·폭이다(문단 표와 같다).
constexpr Vec4 RichCellPadding{0, 6, 32, 6};
constexpr float RichParagraphWidth = 320;
constexpr float RichEllipsisWidth = 240;
constexpr uint32 RichTableColumns = 3;
// 견본 앱 스타일의 크기(96 DPI 포인트)다.
constexpr float RichBigSize = 18;
constexpr float RichSmallSize = 8;

constexpr TextLiteral StylesMarkup =
    Loc("Gallery.RichText.Styles",
        "Mixed <Bold>bold</>, <Italic>italic</>, <Italic><Bold>bold italic</></>, <Big>big</> and "
        "<Small>small</> on one baseline, <Code>Code()</>, <Warning>warning</>, <Error>error</>, "
        "<Muted>muted</>, <U>underline</>, <S>strike</>",
        {.note = "RichText markup; keep the tags and attributes as they are."});
constexpr TextLiteral IconsMarkup =
    Loc("Gallery.RichText.Icons",
        "Settings <icon src=\"Common/Settings\" alt=\"settings\"/> and folder "
        "<icon src=\"Common/Folder\" color=\"AccentFolder\" alt=\"folder\"/> inline",
        {.note = "RichText markup; keep the tags and attributes as they are."});
constexpr TextLiteral ElementMarkup =
    Loc("Gallery.RichText.Element", "Press <button label=\"OK\"/> to <Bold>continue</>",
        {.note = "RichText markup; keep the tags and attributes as they are."});
constexpr TextLiteral ParagraphMarkup =
    Loc("Gallery.RichText.Paragraph",
        "A <Bold>wrapped</> paragraph keeps <Big>mixed</> sizes on each line's own baseline and "
        "breaks before and after inline <icon src=\"Common/Info\" alt=\"info\"/> objects.",
        {.note = "RichText markup; keep the tags and attributes as they are."});
// 링크 견본이다: href(브라우저 — 사람 확인)와 누른 횟수를 세는 id 링크(27.13절).
constexpr TextLiteral LinksMarkupFormat = Loc(
    "Gallery.RichText.Links",
    "Open <a href=\"https://example.com/\">example.com</> in the browser, or <a id=\"count\" "
    "style=\"Bold\">count this click</> (clicked {Count} times)",
    {.note = "RichText markup; keep the tags and attributes. {Count} is the number of clicks."});
constexpr StringView CountLinkId = "count";
// 선택·복사 견본이다(아이콘은 alt로 복사된다 — 27.8절).
constexpr TextLiteral SelectableMarkup =
    Loc("Gallery.RichText.Selectable",
        "Select and copy this <Bold>read-only</> text <icon src=\"Common/Info\" alt=\"(info)\"/> - "
        "drag, double-click a word, Ctrl+A, Ctrl+C, Esc, right-click for the menu",
        {.note = "RichText markup; keep the tags and attributes as they are."});
constexpr TextLiteral EllipsisMarkup = Loc(
    "Gallery.RichText.Ellipsis",
    "<Bold>Long</> rich text with <Code>code</> and an <icon src=\"Common/Settings\"/> icon that "
    "does not fit",
    {.note = "RichText markup; keep the tags and attributes as they are."});

struct RichRowSpec {
    StringView name;
    StringView usage;
    TextLiteral markup;
    float width = 0;
    bool wrap = false;
    TextOverflow overflow = TextOverflow::Clip;
    // 견본을 둘 자리(self-test 접근자)다.
    SharedPtr<RichText>* sample = nullptr;
};

// 링크 견본 글자(누른 횟수 포함)를 만든다.
Result<void> SetLinksText(RichText& rich, uint32 clicks) noexcept {
    return rich.SetText(LinksMarkupFormat.Format({{"Count", clicks}}));
}

} // namespace

Result<SharedPtr<Element>> MakeRichTextTable(GalleryContext& context,
                                             GalleryRichTextSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto grid = SharedPtr<Grid>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto buttons = SharedPtr<GalleryButtonDecorator>::TryMake(allocator, context, samples);
    if (!grid || !shaper || !buttons) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    const RichRowSpec rows[] = {
        {"Styles", "RichText — styles, nested Italic + Bold, sizes", StylesMarkup, 0, false,
         TextOverflow::Clip, &samples.styles},
        {"Inline icon", "<icon src=… color=… alt=…/>", IconsMarkup, 0, false, TextOverflow::Clip,
         &samples.icons},
        {"Inline element", "app decorator — Button child", ElementMarkup, 0, false,
         TextOverflow::Clip, &samples.element},
        {"Links", "<a href=…> opens the browser, <a id=…> runs the callback, Tab focuses",
         LinksMarkupFormat, // 글자는 SetLinksText가 누른 횟수로 서식해 넣는다.
         0, false, TextOverflow::Clip, &samples.links},
        {"Selectable", "SetSelectable — drag, word, Ctrl+A·C, Esc, context menu", SelectableMarkup,
         RichParagraphWidth, true, TextOverflow::Clip, &samples.selectable},
        {"Wrapped", "auto wrap 320", ParagraphMarkup, RichParagraphWidth, true},
        {"Ellipsis - end", "overflow End", EllipsisMarkup, RichEllipsisWidth, false,
         TextOverflow::End},
        {"Ellipsis - middle", "overflow Middle", EllipsisMarkup, RichEllipsisWidth, false,
         TextOverflow::Middle},
    };
    for (uint32 row = 0; row < sizeof(rows) / sizeof(rows[0]); ++row) {
        const RichRowSpec& spec = rows[row];
        auto rich = SharedPtr<RichText>::TryMake(allocator, allocator, shaper.Value());
        if (!rich) {
            return Result<SharedPtr<Element>>::Failure(rich.Error());
        }

        RichText& element = *rich.Value();
        auto ready = element.Initialize({.font = NormalFont});
        RichTextStyleSet& styles = element.Styles();
        if (ready) {
            ready = styles.Set("Big", {.size = RichBigSize});
        }

        if (ready) {
            ready = styles.Set("Small", {.size = RichSmallSize});
        }

        if (ready) {
            ready = styles.Set("U", {.underline = true});
        }

        if (ready) {
            ready = styles.Set("S", {.strikeThrough = true});
        }

        if (ready) {
            ready = element.AddDecorator(buttons.Value());
        }

        // 선택 견본은 OS 클립보드로 복사한다.
        if (spec.sample == &samples.selectable) {
            element.SetSelectable(true);
            element.SetPlatform({.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText});
        }

        if (ready && spec.wrap) {
            ready = element.SetLayoutOptions(spec.width, text::TextAlignment::Left, true);
        }

        if (ready && spec.overflow != TextOverflow::Clip) {
            ready = element.SetOverflow(spec.overflow);
        }

        // 링크 견본: id 링크를 누르면 횟수를 올리고 글자를 다시 만든다(콜백 안 SetText).
        if (ready && spec.sample == &samples.links) {
            element.SetOnLinkClicked(RichText::LinkClickedHandler::CreateLambda(
                [&samples, &element](const RichTextLink& link) noexcept {
                    if (link.Id() != CountLinkId) {
                        return false;
                    }

                    ++samples.linkClicks;
                    if (auto set = SetLinksText(element, samples.linkClicks); !set) {
                        Log::Warning(LogUiDemo, "The link sample could not be updated: {Error}",
                                     ErrorCodeName(set.Error()));
                    }

                    return true;
                }));
            ready = SetLinksText(element, samples.linkClicks);
        } else if (ready) {
            ready = element.SetText(spec.markup);
        }

        SharedPtr<Element> sample = rich.Value();
        if (ready && spec.width > 0 && !spec.wrap) {
            auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
            if (!box) {
                return Result<SharedPtr<Element>>::Failure(box.Error());
            }

            ready = box.Value()->SetWidthOverride(spec.width);
            if (ready) {
                ready = box.Value()->TryAddChild(rich.Value());
            }

            sample = box.Value();
        }

        auto label = MakeText(context, spec.name, NormalFont, ColorRef::Specified(LabelColor));
        auto usage = MakeText(context, spec.usage, SmallFont, ColorRef::Specified(LabelColor));
        if (ready && (!label || !usage)) {
            ready = Result<void>::Failure(!label ? label.Error() : usage.Error());
        }

        if (!ready) {
            return Result<SharedPtr<Element>>::Failure(ready.Error());
        }

        const SharedPtr<Element> cells[RichTableColumns] = {label.Value(), usage.Value(), sample};
        for (uint32 column = 0; column < RichTableColumns; ++column) {
            auto added =
                grid.Value()->TryAddSlot(cells[column], {.column = column,
                                                         .row = row,
                                                         .padding = RichCellPadding,
                                                         .horizontal = StackAlignment::Start,
                                                         .vertical = StackAlignment::Center});
            if (!added) {
                return Result<SharedPtr<Element>>::Failure(added.Error());
            }
        }

        if (spec.sample) {
            *spec.sample = rich.Value();
        }
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

} // namespace rocks::ui::gallery
