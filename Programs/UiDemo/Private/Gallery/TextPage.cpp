#include "TextPage.h"

#include "GalleryMaterials.h"
#include "Markdown/MarkdownSection.h"
#include "RichText/RichTextSection.h"

#include <Core/Text/StringBuilder.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

// UE 페이지 여백 48, 열 좌우 여백 64, 설명 위 64·아래 4, 견본 위아래 4다(ConstructTextGallery).
constexpr float TextPagePadding = 48;
// UE는 열 좌우 64이지만 Rocks는 넷째 열(문자 체계)을 더해 1280 폭에 맞게 줄인다.
constexpr float ColumnPadding = 24;
constexpr float DescriptionBefore = 64;
constexpr float SampleSpacing = 4;
// 아래 묶음의 제목 위 여백과 표 칸 여백이다.
constexpr float SectionBefore = 48;
constexpr Vec4 CellPadding{0, 6, 32, 6};
// 문단 견본 폭이다.
constexpr float ParagraphWidth = 320;
constexpr float EllipsisWidth = 240;
// 말줄임 표지 글자다(U+2026 HORIZONTAL ELLIPSIS).
constexpr StringView EllipsisMarkerText = "\xE2\x80\xA6";
// UE Menu.Heading 자간(1/1000 em, StarshipCoreStyle.cpp 2532–2538행)이다.
constexpr int32 MenuHeadingLetterSpacing = 250;
// 그림자 견본의 오프셋이다.
constexpr Vec2 ShadowOffset{1, 1};
// 글자 외곽선 견본 값이다(Docs/Design/UiToolkit 45.2절 — 어두운 바탕에서 보이는 주황 외곽선).
constexpr float SampleOutlineSize = 2;
constexpr LinearColor SampleOutlineColor{1.0f, 0.35f, 0.05f, 1.0f};
// 외곽선 그림자 견본의 그림자 offset이다.
constexpr Vec2 OutlineShadowOffset{3, 3};
// 속 빈 외곽선 견본의 채움 알파다(채움만 반투명 — separateFillAlpha).
constexpr float HollowFillAlpha = 0.15f;
// 표의 열 수(이름·글꼴 설명·견본)다.
constexpr uint32 TableColumns = 3;

// UE 원래 텍스트 탭의 한 견본이다. text가 null이면 key로 문자열 표에서 찾는다.
struct UeSample {
    const char* description;
    const char* text;
    const char* key;
    FontStyle font;
};

constexpr UeSample RegularSamples[] = {
    {"ROBOTO 10 SLATE    [ ROBOTO 13 FIGMA ]",
     "Normal Text\n\nThe quick brown fox jumps over the lazy dog.\n\nNORMAL TEXT CAPITAL", nullptr,
     NormalFont},
    {"ROBOTO 8 SLATE   [ ROBOTO 11 FIGMA ]",
     "Small Text\n\nThe quick brown fox jumps over the lazy dog.\n\nSMALL TEXT CAPITAL", nullptr,
     SmallFont},
};

constexpr UeSample BoldSamples[] = {
    {"ROBOTO BOLD 10 SLATE   [ ROBOTO 13 FIGMA ]",
     "Normal Text Bold \n\nThe quick brown fox jumps over the lazy dog.\n\nNORMAL TEXT BOLD "
     "CAPITAL",
     nullptr, NormalBoldFont},
    {"ROBOTO BOLD 8 SLATE   [ ROBOTO 11 FIGMA ]",
     "Small Text Bold \n\nThe quick brown fox jumps over the lazy dog.\n\nSMALL TEXT BOLD CAPITAL",
     nullptr, SmallBoldFont},
};

// UE 셋째 열(SUB-TYPEFACES - MATH·이모지, 591–605행)이다.
constexpr UeSample SubTypefaceSamples[] = {
    {"SUB-TYPEFACES - MATH", nullptr, "sample.math", NormalFont},
    {"SUB-TYPEFACES - EMOJI", nullptr, "sample.emoji", NormalFont},
};

// Rocks 데모 글꼴의 문자 체계 열이다(넷째 열).
constexpr UeSample ScriptSamples[] = {
    {"HANGUL (NANUM GOTHIC)", nullptr, "pangram.hangul", NormalFont},
    {"ARABIC (NOTO NASKH, RTL)", nullptr, "sample.arabic", NormalFont},
    {"BIDI", nullptr, "sample.bidi", NormalFont},
};

// 글꼴 지정 한 행이다(14장 2절).
struct FontRow {
    const char* key;
    FontStyle font;
    ColorRef color;
    const char* sampleKey;
};

constexpr ColorRef Inherit{ColorSource::Foreground};
constexpr ColorRef Subdued{ColorSource::SubduedForeground};
constexpr ColorRef White25{ColorSource::Theme, ThemeSlot::White25};
constexpr ColorRef White{ColorSource::Theme, ThemeSlot::White};

constexpr FontRow CoreFonts[] = {
    {"Normal (NormalFont)", {Typeface::Regular, 10}, Inherit, "pangram.latin"},
    {"NormalItalic", {Typeface::Italic, 10}, Inherit, "pangram.latin"},
    {"NormalBold (NormalFontBold)", {Typeface::Bold, 10}, Inherit, "pangram.latin"},
    {"NormalBoldItalic", {Typeface::BoldItalic, 10}, Inherit, "pangram.latin"},
    {"Small (SmallFont)", {Typeface::Regular, 8}, Inherit, "pangram.latin"},
    {"SmallBold (SmallFontBold)", {Typeface::Bold, 8}, Inherit, "pangram.latin"},
    {"Large (Font.Large)", {Typeface::Regular, 14}, Inherit, "pangram.latin"},
    {"LargeBold (Font.Large.Bold)", {Typeface::Bold, 14}, Inherit, "pangram.latin"},
};

constexpr FontRow HeadingFonts[] = {
    {"HeadingMedium", {Typeface::BoldCondensed, 33}, Inherit, "pangram.latin.caps"},
    {"HeadingSmall", {Typeface::BoldCondensed, 21}, Inherit, "pangram.latin.caps"},
    {"HeadingExtraSmall", {Typeface::BoldCondensed, 15}, Inherit, "pangram.latin.caps"},
};

constexpr FontRow PurposeFonts[] = {
    {"ToolTip.Font", {Typeface::Regular, 9}, Inherit, "pangram.latin"},
    {"HintText", {Typeface::Italic, 8}, Subdued, "pangram.latin"},
    {"MonospacedText", {Typeface::Mono, 10}, Inherit, "sample.mono"},
    {"Log.Normal", {Typeface::Mono, 9}, Inherit, "sample.log"},
    {"Menu.Heading", {Typeface::Bold, 7, MenuHeadingLetterSpacing}, White25, "pangram.latin.caps"},
    {"Menu.Keybinding", {Typeface::Regular, 8}, Inherit, "pangram.latin"},
    {"PrimaryButtonText", {Typeface::Bold, 10}, Inherit, "pangram.latin"},
    {"NotificationList.FontBold", {Typeface::Bold, 12}, Inherit, "pangram.latin"},
    {"NotificationList.FontLight", {Typeface::Light, 12}, Inherit, "pangram.latin"},
    {"PropertyWindow.NormalFont", {Typeface::Regular, 8}, Inherit, "pangram.latin"},
    {"PropertyWindow.BoldFont", {Typeface::Bold, 8}, Inherit, "pangram.latin"},
    {"DetailsView.CategoryFontStyle", {Typeface::Bold, 8}, Inherit, "pangram.latin"},
    {"DetailsView.NameTextBlockStyle", {Typeface::Regular, 11}, White, "pangram.latin"},
};

constexpr FontRow TypefaceFonts[] = {
    {"Regular", {Typeface::Regular, 14}, Inherit, "pangram.latin"},
    {"Medium", {Typeface::Medium, 14}, Inherit, "pangram.latin"},
    {"Light", {Typeface::Light, 14}, Inherit, "pangram.latin"},
    {"VeryLight", {Typeface::VeryLight, 14}, Inherit, "pangram.latin"},
    {"Bold", {Typeface::Bold, 14}, Inherit, "pangram.latin"},
    {"Black", {Typeface::Black, 14}, Inherit, "pangram.latin"},
    {"Italic", {Typeface::Italic, 14}, Inherit, "pangram.latin"},
    {"BoldItalic", {Typeface::BoldItalic, 14}, Inherit, "pangram.latin"},
    {"BlackItalic", {Typeface::BlackItalic, 14}, Inherit, "pangram.latin"},
    {"BoldCondensed", {Typeface::BoldCondensed, 14}, Inherit, "pangram.latin"},
    {"BoldCondensedItalic", {Typeface::BoldCondensedItalic, 14}, Inherit, "pangram.latin"},
    {"Mono", {Typeface::Mono, 14}, Inherit, "pangram.latin"},
};

constexpr FontRow ScriptFonts[] = {
    {"Latin (Roboto)", {Typeface::Regular, 14}, Inherit, "pangram.latin"},
    {"Hangul (NanumGothic)", {Typeface::Regular, 14}, Inherit, "sample.hangul"},
    {"Arabic (Noto Naskh, RTL)", {Typeface::Regular, 14}, Inherit, "sample.arabic"},
    {"Mixed direction (BiDi)", {Typeface::Regular, 14}, Inherit, "sample.bidi"},
    {"Emoji (last resort)", {Typeface::Regular, 14}, Inherit, "sample.emoji"},
    {"Chinese (DroidSansFallback)", {Typeface::Regular, 14}, Inherit, "sample.cjk.hans"},
    {"Japanese kana (DroidSansFallback)", {Typeface::Regular, 14}, Inherit, "sample.cjk.kana"},
    {"Box drawing, fullwidth (DroidSansFallback)", {Typeface::Regular, 14}, Inherit, "sample.box"},
    {"Math symbols", {Typeface::Regular, 14}, Inherit, "sample.math"},
};

struct FontSection {
    const char* title;
    Span<const FontRow> rows;
};

// 글꼴 지정 설명(예 "BoldCondensed 33")을 만든다.
Result<SharedPtr<TextLabel>> MakeSpec(GalleryContext& context, const FontStyle& font) noexcept {
    StringBuilder<> spec(context.allocator);
    auto formatted =
        spec.TryAppendFormat("{} {}", TypefaceName(font.typeface), static_cast<int32>(font.size));
    if (formatted && font.letterSpacing != 0) {
        formatted = spec.TryAppendFormat(", spacing {}", font.letterSpacing);
    }

    if (!formatted) {
        return Result<SharedPtr<TextLabel>>::Failure(formatted.Error());
    }

    return MakeText(context, spec.View(), SmallFont, ColorRef::Specified(LabelColor));
}

Result<SharedPtr<Element>> MakeUeColumn(GalleryContext& context,
                                        Span<const UeSample> samples) noexcept {
    auto stack = SharedPtr<VerticalStack>::TryMake(context.allocator, context.allocator);
    if (!stack) {
        return Result<SharedPtr<Element>>::Failure(stack.Error());
    }

    for (const UeSample& sample : samples) {
        const StringView value =
            sample.text ? StringView(sample.text) : context.strings.Get(sample.key);
        auto description = MakeSectionTitle(context, sample.description);
        auto text = MakeText(context, value, sample.font);
        if (!description || !text) {
            return Result<SharedPtr<Element>>::Failure(!description ? description.Error()
                                                                    : text.Error());
        }

        auto added =
            stack.Value()->TryAddSlot(description.Value(), {.before = DescriptionBefore,
                                                            .after = SampleSpacing,
                                                            .alignment = StackAlignment::Start});
        if (added) {
            added = stack.Value()->TryAddSlot(text.Value(), {.before = SampleSpacing,
                                                             .after = SampleSpacing,
                                                             .alignment = StackAlignment::Start});
        }

        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(stack.Value());
}

// 행 [이름][글꼴 설명][견본]을 격자에 더한다.
Result<void> AddRow(GalleryContext& context, Grid& grid, uint32 row, StringView name,
                    const SharedPtr<Element>& spec, const SharedPtr<Element>& sample) noexcept {
    auto label = MakeText(context, name, NormalFont, ColorRef::Specified(LabelColor));
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    const SharedPtr<Element> cells[TableColumns] = {label.Value(), spec, sample};
    for (uint32 column = 0; column < TableColumns; ++column) {
        auto added = grid.TryAddSlot(cells[column], {.column = column,
                                                     .row = row,
                                                     .padding = CellPadding,
                                                     .horizontal = StackAlignment::Start,
                                                     .vertical = StackAlignment::Center});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> MakeFontTable(GalleryContext& context,
                                         Span<const FontRow> rows) noexcept {
    auto grid = SharedPtr<Grid>::TryMake(context.allocator, context.allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    for (usize i = 0; i < rows.Size(); ++i) {
        const FontRow& row = rows[i];
        auto spec = MakeSpec(context, row.font);
        auto sample = MakeText(context, context.strings.Get(row.sampleKey), row.font, row.color);
        if (!spec || !sample) {
            return Result<SharedPtr<Element>>::Failure(!spec ? spec.Error() : sample.Error());
        }

        auto added = AddRow(context, *grid.Value(), static_cast<uint32>(i), row.key, spec.Value(),
                            sample.Value());
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

// 문단 기능 견본이다(줄바꿈·정렬·말줄임·밑줄·취소선·그림자).
Result<SharedPtr<Element>> MakeParagraphTable(GalleryContext& context) noexcept {
    auto grid = SharedPtr<Grid>::TryMake(context.allocator, context.allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    uint32 row = 0;
    BuildStatus status;
    const auto add = [&](StringView name, StringView usage,
                         Result<SharedPtr<TextLabel>> sample) noexcept {
        if (!status.Take(sample)) {
            return;
        }

        auto spec = MakeText(context, usage, SmallFont, ColorRef::Specified(LabelColor));
        if (!status.Take(spec)) {
            return;
        }

        auto added = AddRow(context, *grid.Value(), row++, name, spec.Value(), sample.Value());
        status.Take(added);
    };
    const StringView wrap = context.strings.Get("sample.wrap");
    const auto aligned = [&](text::TextAlignment alignment) noexcept {
        auto label = MakeText(context, wrap);
        if (label) {
            auto set = label.Value()->SetLayoutOptions(ParagraphWidth, alignment, true);
            if (!set) {
                return Result<SharedPtr<TextLabel>>::Failure(set.Error());
            }
        }

        return label;
    };
    add("Wrap - left", "SetLayoutOptions(320, Left, autoWrap)", aligned(text::TextAlignment::Left));
    add("Wrap - center", "SetLayoutOptions(320, Center, autoWrap)",
        aligned(text::TextAlignment::Center));
    add("Wrap - right", "SetLayoutOptions(320, Right, autoWrap)",
        aligned(text::TextAlignment::Right));

    // 넘침 정책(UW4o): 같은 긴 글자를 정책마다 나란히 둔다. 잘린 글자는 머무르면 전체가 툴팁으로
    // 보인다(SetFullTextToolTip).
    auto marker = MakeText(context, EllipsisMarkerText);
    if (status.Take(marker)) {
        const SharedPtr<TextLabel> dots = marker.Value();
        const auto overflowed = [&](StringView key, TextOverflow overflow,
                                    text::TextAlignment alignment =
                                        text::TextAlignment::Left) noexcept {
            auto label = MakeText(context, context.strings.Get(key));
            if (!label) {
                return label;
            }

            // 한 줄(줄바꿈 없음)로 두고 받는 폭은 아래 상자가 정한다.
            label.Value()->SetEllipsisMarker(dots);
            label.Value()->SetOverflow(overflow);
            auto set = label.Value()->SetLayoutOptions(0, alignment, false);
            if (set) {
                set = label.Value()->SetFullTextToolTip(true);
            }

            return set ? Move(label) : Result<SharedPtr<TextLabel>>::Failure(set.Error());
        };
        // 견본 폭을 EllipsisWidth로 묶어 행에 둔다.
        const auto addBoxed = [&](StringView name, StringView usage,
                                  Result<SharedPtr<TextLabel>> sample) noexcept {
            auto box = SharedPtr<SizeBox>::TryMake(context.allocator, context.allocator);
            auto spec = MakeText(context, usage, SmallFont, ColorRef::Specified(LabelColor));
            if (!status.Take(sample) || !status.Take(box) || !status.Take(spec)) {
                return;
            }

            auto set = box.Value()->SetWidthOverride(EllipsisWidth);
            if (set) {
                set = box.Value()->TryAddChild(sample.Value());
            }

            if (status.Take(set)) {
                auto added = AddRow(context, *grid.Value(), row++, name, spec.Value(), box.Value());
                status.Take(added);
            }
        };
        addBoxed("Overflow - clip", "SetOverflow(Clip)",
                 overflowed("sample.ellipsis", TextOverflow::Clip));
        addBoxed("Overflow - end", "SetOverflow(End)",
                 overflowed("sample.ellipsis", TextOverflow::End));
        addBoxed("Overflow - middle", "SetOverflow(Middle)",
                 overflowed("sample.ellipsis", TextOverflow::Middle));
        addBoxed("Overflow - start", "SetOverflow(Start) - keeps the end of paths",
                 overflowed("sample.path", TextOverflow::Start));
        addBoxed("Overflow - end, centered", "SetOverflow(End) + Center",
                 overflowed("sample.ellipsis", TextOverflow::End, text::TextAlignment::Center));
        addBoxed("Overflow - Hangul middle", "SetOverflow(Middle)",
                 overflowed("sample.hangul.long", TextOverflow::Middle));
        addBoxed("Overflow - Arabic end (RTL)", "SetOverflow(End) - logical end is on the left",
                 overflowed("sample.arabic.long", TextOverflow::End));
        addBoxed("Overflow - BiDi start", "SetOverflow(Start) - visual order",
                 overflowed("sample.bidi.long", TextOverflow::Start));

        // 여러 줄 끝 말줄임: 두 줄 높이에 넣은 긴 문단의 마지막 줄 끝에 표지를 둔다.
        auto paragraph = MakeText(context, wrap);
        auto box = SharedPtr<SizeBox>::TryMake(context.allocator, context.allocator);
        if (status.Take(paragraph) && status.Take(box)) {
            paragraph.Value()->SetEllipsisMarker(dots);
            paragraph.Value()->SetOverflow(TextOverflow::MultiLineEnd);
            auto set =
                paragraph.Value()->SetLayoutOptions(EllipsisWidth, text::TextAlignment::Left, true);
            if (set) {
                set = paragraph.Value()->SetFullTextToolTip(true);
            }

            if (set) {
                set = box.Value()->SetHeightOverride(2 * paragraph.Value()->LineStride());
            }

            if (set) {
                set = box.Value()->SetWidthOverride(EllipsisWidth);
            }

            if (set) {
                set = box.Value()->TryAddChild(paragraph.Value());
            }

            auto spec = MakeText(context, "SetOverflow(MultiLineEnd) in a 2-line box", SmallFont,
                                 ColorRef::Specified(LabelColor));
            if (status.Take(set) && status.Take(spec)) {
                auto added = AddRow(context, *grid.Value(), row++, "Overflow - multi-line end",
                                    spec.Value(), box.Value());
                status.Take(added);
            }
        }
    }

    {
        auto underline = MakeText(context, context.strings.Get("pangram.latin"));
        auto strike = MakeText(context, context.strings.Get("pangram.latin"));
        auto shadow = MakeText(context, context.strings.Get("pangram.latin"), LargeFont);
        if (status.Take(underline) && status.Take(strike) && status.Take(shadow)) {
            underline.Value()->SetDecoration(true, false);
            strike.Value()->SetDecoration(false, true);
            auto set = shadow.Value()->SetParagraphStyle({}, ShadowOffset, {0, 0, 0, 1});
            add("Underline", "SetDecoration(underline)", Move(underline));
            add("Strikethrough", "SetDecoration(strike)", Move(strike));
            if (status.Take(set)) {
                add("Shadow", "SetParagraphStyle(shadow)", Move(shadow));
            }
        }
    }

    // 글자 외곽선(TX-OL — 45.2절): 둥근·각진 모서리, 채움만 반투명, 그림자에도 외곽선.
    {
        const ColorRef outlineColor = ColorRef::Specified(SampleOutlineColor);
        const auto outlined = [&](const FontOutline& outline, Vec2 shadowOffset,
                                  float fillAlpha) noexcept {
            auto label = MakeText(context, context.strings.Get("pangram.latin"), LargeFont);
            if (!label) {
                return label;
            }

            auto set = label.Value()->SetOutline(outline);
            if (set && shadowOffset != Vec2{}) {
                set = label.Value()->SetParagraphStyle({}, shadowOffset, {0, 0, 0, 1});
            }

            if (fillAlpha < 1) {
                label.Value()->SetColor(LinearColor{1, 1, 1, fillAlpha});
            }

            return set ? Move(label) : Result<SharedPtr<TextLabel>>::Failure(set.Error());
        };
        add("Outline", "SetOutline({size 2})",
            outlined({.size = SampleOutlineSize, .color = outlineColor}, {}, 1));
        add("Outline - mitered", "SetOutline({size 2, mitered})",
            outlined({.size = SampleOutlineSize, .mitered = true, .color = outlineColor}, {}, 1));
        add("Outline - hollow", "SetOutline({separateFillAlpha}) + fill alpha 0.15",
            outlined({.size = SampleOutlineSize, .separateFillAlpha = true, .color = outlineColor},
                     {}, HollowFillAlpha));
        add("Outline - with shadow", "SetOutline({applyToDropShadows}) + shadow (3, 3)",
            outlined({.size = SampleOutlineSize, .applyToDropShadows = true, .color = outlineColor},
                     OutlineShadowOffset, 1));
    }

    if (!status.Ok()) {
        return Result<SharedPtr<Element>>::Failure(status.Error());
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

// 글꼴 에셋 견본이다(Docs/Design/Font 14.7절): 문자 셋을 섞은 글을 두 크기와 외곽선으로 보인다.
// 쿠킹이 없으면 안내 글자 한 줄이다.
Result<SharedPtr<Element>> MakeFontAssetTable(GalleryContext& context,
                                              FontAssetSample& sample) noexcept {
    Allocator& allocator = context.allocator;
    auto grid = SharedPtr<Grid>::TryMake(allocator, allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    uint32 row = 0;
    const auto add = [&](StringView name, StringView usage,
                         const SharedPtr<TextLabel>& label) noexcept {
        auto spec = MakeText(context, usage, SmallFont, ColorRef::Specified(LabelColor));
        return spec ? AddRow(context, *grid.Value(), row++, name, spec.Value(), label)
                    : Result<void>::Failure(spec.Error());
    };
    GalleryMaterials* materials = context.materials;
    if (materials == nullptr || materials->FontSource() == UiFontSourceId::None) {
        auto notice = MakeText(context, "Cook Programs/UiDemo/GalleryContent to see font assets",
                               NormalFont, ColorRef::Specified(LabelColor));
        if (!notice) {
            return Result<SharedPtr<Element>>::Failure(notice.Error());
        }

        if (auto added = add("GalleryFont", "FontStyle::font", notice.Value()); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }

        sample.notice = true;
        return Result<SharedPtr<Element>>::Success(grid.Value());
    }

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text,
                                                     materials->FontSource());
    if (!shaper) {
        return Result<SharedPtr<Element>>::Failure(shaper.Error());
    }

    sample.shaper = shaper.Value();
    const UiAssetKey font = materials->AssetKey(GalleryAsset::Font);
    const FontOutline outline{.size = SampleOutlineSize,
                              .color = ColorRef::Specified(SampleOutlineColor)};

    struct Row {
        const char* name;
        const char* usage;
        FontStyle style;
        SharedPtr<TextLabel>* label;
    };

    const Row rows[] = {{"GalleryFont 10",
                         "FontStyle::font = GalleryFont",
                         {.size = NormalFontSize, .font = font},
                         &sample.normal},
                        {"GalleryFont 14",
                         "FontStyle::font, size 14",
                         {.size = LargeFontSize, .font = font},
                         &sample.large},
                        {"GalleryFont 14 - outline",
                         "FontStyle::font, outline 2",
                         {.size = LargeFontSize, .outline = outline, .font = font},
                         &sample.outlined}};
    for (const Row& entry : rows) {
        auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        if (!label) {
            return Result<SharedPtr<Element>>::Failure(label.Error());
        }

        if (auto bound = label.Value()->BindText(
                Text::FromValue(context.strings.Get("sample.bidi")), sample.shaper, entry.style);
            !bound) {
            return Result<SharedPtr<Element>>::Failure(bound.Error());
        }

        *entry.label = label.Value();
        if (auto added = add(entry.name, entry.usage, label.Value()); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

} // namespace

Result<SharedPtr<Element>> BuildTextPage(GalleryContext& context, GalleryRichTextSamples& richText,
                                         FontAssetSample& fontAsset) noexcept {
    Allocator& allocator = context.allocator;
    auto page = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto columns = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(page, columns, scroll); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    // UE 원래 텍스트 탭의 세 열 + Rocks 문자 체계 열.
    const Span<const UeSample> ueColumns[] = {RegularSamples, BoldSamples, SubTypefaceSamples,
                                              ScriptSamples};
    for (const Span<const UeSample>& samples : ueColumns) {
        auto column = MakeUeColumn(context, samples);
        if (!column) {
            return column;
        }

        auto added = columns.Value()->TryAddSlot(
            column.Value(),
            {.before = ColumnPadding, .after = ColumnPadding, .alignment = StackAlignment::Start});
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    auto added = page.Value()->TryAddSlot(columns.Value(), {.alignment = StackAlignment::Start});
    if (!added) {
        return Result<SharedPtr<Element>>::Failure(added.Error());
    }

    const auto section = [&](StringView title, Result<SharedPtr<Element>> body) noexcept {
        if (!body) {
            return Result<void>::Failure(body.Error());
        }

        auto heading = MakeSectionTitle(context, title);
        if (!heading) {
            return Result<void>::Failure(heading.Error());
        }

        auto result = page.Value()->TryAddSlot(
            heading.Value(),
            {.before = SectionBefore, .after = SampleSpacing, .alignment = StackAlignment::Start});
        if (!result) {
            return result;
        }

        return page.Value()->TryAddSlot(body.Value(), {.alignment = StackAlignment::Start});
    };
    const FontSection sections[] = {{"CORE FONTS", CoreFonts},
                                    {"HEADINGS", HeadingFonts},
                                    {"PURPOSE FONTS", PurposeFonts},
                                    {"TYPEFACES", TypefaceFonts},
                                    {"WRITING SYSTEMS", ScriptFonts}};
    for (const FontSection& entry : sections) {
        if (auto result = section(entry.title, MakeFontTable(context, entry.rows)); !result) {
            return Result<SharedPtr<Element>>::Failure(result.Error());
        }
    }

    if (auto result = section("FONT ASSET", MakeFontAssetTable(context, fontAsset)); !result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    if (auto result = section("PARAGRAPH", MakeParagraphTable(context)); !result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    if (auto result = section("RICH TEXT", MakeRichTextTable(context, richText)); !result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    if (auto result = section("MARKDOWN", MakeMarkdownSample(context, richText)); !result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    auto padded = PadContent(context, page.Value(),
                             {TextPagePadding, TextPagePadding, TextPagePadding, TextPagePadding});
    if (!padded) {
        return padded;
    }

    if (auto result = scroll.Value()->TryAddChild(padded.Value()); !result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return Result<SharedPtr<Element>>::Success(scroll.Value());
}

} // namespace rocks::ui::gallery
