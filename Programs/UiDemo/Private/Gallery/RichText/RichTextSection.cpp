#include "RichTextSection.h"

#include "GalleryButtonDecorator.h"

#include "../../DemoTextShaper.h"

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

constexpr StringView StylesMarkup =
    "Mixed <Bold>bold</>, <Italic>italic</>, <Italic><Bold>bold italic</></>, <Big>big</> and "
    "<Small>small</> on one baseline, <Code>Code()</>, <Warning>warning</>, <Error>error</>, "
    "<Muted>muted</>, <U>underline</>, <S>strike</>";
constexpr StringView IconsMarkup =
    "Settings <icon src=\"Common/Settings\" alt=\"settings\"/> and folder "
    "<icon src=\"Common/Folder\" color=\"AccentFolder\" alt=\"folder\"/> inline";
constexpr StringView ElementMarkup = "Press <button label=\"OK\"/> to <Bold>continue</>";
constexpr StringView ParagraphMarkup =
    "A <Bold>wrapped</> paragraph keeps <Big>mixed</> sizes on each line's own baseline and "
    "breaks before and after inline <icon src=\"Common/Info\" alt=\"info\"/> objects.";
constexpr StringView EllipsisMarkup =
    "<Bold>Long</> rich text with <Code>code</> and an <icon src=\"Common/Settings\"/> icon that "
    "does not fit";

struct RichRowSpec {
    StringView name;
    StringView usage;
    StringView markup;
    float width = 0;
    bool wrap = false;
    TextOverflow overflow = TextOverflow::Clip;
};

} // namespace

Result<SharedPtr<Element>> MakeRichTextTable(GalleryContext& context,
                                             GalleryRichTextSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto grid = SharedPtr<Grid>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<DemoTextShaper>::TryMake(allocator, allocator, context.text);
    auto buttons = SharedPtr<GalleryButtonDecorator>::TryMake(allocator, context, samples);
    if (!grid || !shaper || !buttons) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    const RichRowSpec rows[] = {
        {"Styles", "RichText — styles, nested Italic + Bold, sizes", StylesMarkup},
        {"Inline icon", "<icon src=… color=… alt=…/>", IconsMarkup},
        {"Inline element", "app decorator — Button child", ElementMarkup},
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

        if (ready && spec.wrap) {
            ready = element.SetLayoutOptions(spec.width, text::TextAlignment::Left, true);
        }

        if (ready && spec.overflow != TextOverflow::Clip) {
            ready = element.SetOverflow(spec.overflow);
        }

        auto markup = Text::Invariant(allocator, spec.markup);
        if (ready) {
            ready =
                markup ? element.SetText(markup.Value()) : Result<void>::Failure(markup.Error());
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

        if (row == 0) {
            samples.styles = rich.Value();
        } else if (row == 1) {
            samples.icons = rich.Value();
        } else if (row == 2) {
            samples.element = rich.Value();
        }
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

} // namespace rocks::ui::gallery
