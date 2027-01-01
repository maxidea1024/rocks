#include <UiFramework/Text/Markdown/MarkdownView.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMarkdownView{"UiFramework.Markdown"};
// 앱 스타일 키다(20.11절).
constexpr StringView MarkdownStyleName = "Markdown";
// 블록 RichText 스타일 집합에 더하는 이름이다(28.2절 — 문서 마크업이 쓴다).
constexpr StringView MarkdownStrikeStyle = "Strike";
constexpr StringView MarkdownCodeStyle = "Code";
constexpr Vec2 MarkdownCopyIconSize{14.0f, 14.0f};

bool HasAncestor(Span<const MarkdownBlock> blocks, usize index, MarkdownBlockKind kind) noexcept {
    for (usize parent = blocks[index].parent; parent != MarkdownDocument::NoParent;
         parent = blocks[parent].parent) {
        if (blocks[parent].kind == kind) {
            return true;
        }
    }

    return false;
}

text::TextAlignment CellAlignment(MarkdownAlignment alignment) noexcept {
    switch (alignment) {
    case MarkdownAlignment::Center:
        return text::TextAlignment::Center;
    case MarkdownAlignment::Right:
        return text::TextAlignment::Right;
    default:
        return text::TextAlignment::Left;
    }
}

bool IsTextBlock(MarkdownBlockKind kind) noexcept {
    return kind == MarkdownBlockKind::Paragraph || kind == MarkdownBlockKind::Heading ||
           kind == MarkdownBlockKind::CodeBlock || kind == MarkdownBlockKind::TableCell;
}

} // namespace

MarkdownView::MarkdownView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), shownSource_(allocator),
      records_(allocator), decorators_(allocator), columnMin_(allocator), columnMax_(allocator),
      columnWidth_(allocator) {
    style_ = DefaultMarkdownStyle();
    // 넘친 표는 뷰 경계에서 잘린다(28.3절 — 가로 스크롤은 후속).
    SetClipToBounds(true);
}

MarkdownView::~MarkdownView() noexcept = default;

Result<void> MarkdownView::Initialize(const TextStyle& style) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!math::IsFinite(style.font.size) || style.font.size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto document = UniquePtr<MarkdownDocument>::TryMake(allocator_, allocator_);
    auto staging = UniquePtr<MarkdownDocument>::TryMake(allocator_, allocator_);
    if (!document || !staging) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 두 문서가 같은 해석기를 본다(바꿔 끼워도 앱 해석기가 남는다).
    document.Value()->SetImageResolver(
        MarkdownDocument::ImageResolver::CreateRaw(this, &MarkdownView::ResolveImage));
    staging.Value()->SetImageResolver(
        MarkdownDocument::ImageResolver::CreateRaw(this, &MarkdownView::ResolveImage));
    document_ = Move(document.Value());
    staging_ = Move(staging.Value());
    textStyle_ = style;
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> MarkdownView::SetMarkdown(const Text& markdown) noexcept {
    if (!initialized_ || !shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String source(allocator_);
    if (auto resolved = ResolveSource(markdown, source); !resolved) {
        return resolved;
    }

    Text copy = markdown.Clone();

    if (auto rebuilt = Rebuild(source.View(), /*keepsBlocks*/ true); !rebuilt) {
        return rebuilt;
    }

    markdown_ = Move(copy);
    shownSource_ = Move(source);
    return Result<void>::Success();
}

Result<void> MarkdownView::SetTextStyle(const TextStyle& style) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(style.font.size) || style.font.size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextStyle previous = textStyle_;
    textStyle_ = style;
    auto refreshed = Refresh();
    if (!refreshed) {
        textStyle_ = previous;
    }

    return refreshed;
}

const Text& MarkdownView::GetMarkdown() const noexcept {
    return markdown_;
}

Result<void> MarkdownView::Refresh() noexcept {
    if (!initialized_ || !shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String source(allocator_);
    if (auto resolved = ResolveSource(markdown_, source); !resolved) {
        return resolved;
    }

    auto rebuilt = Rebuild(source.View(), /*keepsBlocks*/ false);
    if (rebuilt) {
        shownSource_ = Move(source);
    }

    return rebuilt;
}

Result<void> MarkdownView::ResolveSource(const Text& markdown, String& out) const noexcept {
    out.Clear();
    if (!markdown.IsValid()) {
        return Result<void>::Success();
    }

    auto resolved = ResolveDisplayText(markdown, out);
    if (!resolved && resolved.Error() != ErrorCode::OutOfMemory) {
        return Result<void>::Success();
    }

    return resolved;
}

void MarkdownView::ApplyTextContext(const UiHostServices&) noexcept {
    if (!initialized_ || !shaper_ || !markdown_.IsValid()) {
        return;
    }

    String source(allocator_);
    if (auto resolved = ResolveSource(markdown_, source); !resolved) {
        Log::Error(LogMarkdownView, "Markdown text could not be resolved for its window: {Error}",
                   ErrorCodeName(resolved.Error()));
        return;
    }

    // 같은 글자면(번역 없는 문구·같은 번역) 블록을 다시 만들지 않는다.
    if (source.View() == shownSource_.View()) {
        return;
    }

    if (auto rebuilt = Rebuild(source.View(), /*keepsBlocks*/ false); !rebuilt) {
        Log::Error(LogMarkdownView,
                   "Markdown blocks could not be rebuilt for the window language: {Error}",
                   ErrorCodeName(rebuilt.Error()));
        return;
    }

    shownSource_ = Move(source);
}

const MarkdownDocument* MarkdownView::Document() const noexcept {
    return document_.Get();
}

void MarkdownView::ChangeStyle(const MarkdownStyle& style) noexcept {
    // 제목 비율·글자색·문장 안 코드의 모양은 블록 RichText에 구워 두므로 다시 만든다(28.3절). 그
    // 밖은 배치만 다시.
    bool textChanged = !(style.quoteText == style_.quoteText) ||
                       style.lineHeightScale != style_.lineHeightScale ||
                       !(style.inlineCode == style_.inlineCode) ||
                       style.inlineCodeRadius != style_.inlineCodeRadius ||
                       !(style.inlineCodeText == style_.inlineCodeText) ||
                       style.tableHeaderBold != style_.tableHeaderBold ||
                       !(style.tableHeaderText == style_.tableHeaderText) ||
                       !(style.tableText == style_.tableText);
    for (usize i = 0; i < MarkdownStyle::HeadingLevels; ++i) {
        textChanged = textChanged || style.headingScale[i] != style_.headingScale[i];
    }

    style_ = style;
    arrangedWidth_ = 0;
    InvalidateLayout();
    if (textChanged && document_ && !records_.IsEmpty()) {
        if (auto refreshed = Refresh(); !refreshed) {
            Log::Warning(LogMarkdownView,
                         "Markdown blocks could not be rebuilt for a new style: {Error}",
                         ErrorCodeName(refreshed.Error()));
        }
    }
}

void MarkdownView::SetStyle(const MarkdownStyle& style) noexcept {
    explicitStyle_ = true;
    ChangeStyle(style);
}

const MarkdownStyle& MarkdownView::Style() const noexcept {
    return style_;
}

void MarkdownView::ApplyStyles(const UiHostServices& host) noexcept {
    if (explicitStyle_) {
        return;
    }

    // Prepass는 자식 측정 전에 이것을 부르므로 여기서 블록을 다시 만들어도 새 블록이 바로 측정된다.
    const MarkdownStyle* found = host.FindStyle<MarkdownStyle>(MarkdownStyleName);
    const MarkdownStyle& next = found ? *found : DefaultMarkdownStyle();
    if (!(next == style_)) {
        ChangeStyle(next);
    }
}

Result<void> MarkdownView::AddDecorator(const SharedPtr<RichTextDecorator>& decorator) noexcept {
    if (!decorator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    blocksStale_ = true;
    return decorators_.TryPushBack(decorator);
}

void MarkdownView::SetImageResolver(MarkdownDocument::ImageResolver&& resolver) noexcept {
    imageResolver_ = Move(resolver);
    blocksStale_ = true;
}

bool MarkdownView::ResolveImage(StringView source, StringView alt, String& markup) noexcept {
    return imageResolver_.IsBound() && imageResolver_.Execute(source, alt, markup);
}

void MarkdownView::SetOnLinkClicked(RichText::LinkClickedHandler&& handler) noexcept {
    onLinkClicked_ = Move(handler);
}

void MarkdownView::SetSelectable(bool selectable) noexcept {
    selectable_ = selectable;
    for (const BlockRecord& record : records_) {
        if (record.text) {
            record.text->SetSelectable(selectable);
        }
    }
}

void MarkdownView::SetPlatform(const Platform& platform) noexcept {
    platform_ = platform;
    for (const BlockRecord& record : records_) {
        if (record.text) {
            record.text->SetPlatform(platform);
        }
    }
}

void MarkdownView::SetCopiesCode(bool copies) noexcept {
    blocksStale_ = blocksStale_ || copiesCode_ != copies;
    copiesCode_ = copies;
}

void MarkdownView::SetCodeColorizer(CodeColorizer&& colorizer) noexcept {
    codeColorizer_ = Move(colorizer);
    blocksStale_ = true;
}

void MarkdownView::SetTableFooter(TableFooter&& footer) noexcept {
    tableFooter_ = Move(footer);
    blocksStale_ = true;
}

SharedPtr<Element> MarkdownView::TableFooterElement(usize index) const noexcept {
    return index < records_.Size() ? records_[index].footer : SharedPtr<Element>{};
}

usize MarkdownView::BlockCount() const noexcept {
    return records_.Size();
}

MarkdownBlockKind MarkdownView::BlockKind(usize index) const noexcept {
    return index < records_.Size() ? document_->Blocks()[index].kind : MarkdownBlockKind::Paragraph;
}

SharedPtr<RichText> MarkdownView::BlockElement(usize index) const noexcept {
    return index < records_.Size() ? records_[index].text : SharedPtr<RichText>{};
}

Optional<Box2<float>> MarkdownView::BlockBounds(usize index) const noexcept {
    if (index >= records_.Size() || !records_[index].placed) {
        return {};
    }

    return records_[index].bounds;
}

Optional<Box2<float>> MarkdownView::MarkerBounds(usize index) const noexcept {
    if (index >= records_.Size() || !records_[index].markerPlaced) {
        return {};
    }

    return records_[index].markerBounds;
}

StringView MarkdownView::HeadingSlug(usize index) const noexcept {
    return index < records_.Size() ? document_->Slug(document_->Blocks()[index]) : StringView{};
}

Result<void> MarkdownView::ScrollToHeading(StringView slug) noexcept {
    const usize heading = document_ ? document_->FindHeading(slug) : MarkdownDocument::NoParent;
    if (heading == MarkdownDocument::NoParent || !records_[heading].text) {
        Log::Warning(LogMarkdownView, "Markdown link target #{Slug} has no heading", slug);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (Element* node = Parent(); node; node = node->Parent()) {
        if (auto* scroll = ElementCast<ScrollView>(node)) {
            return scroll->ScrollIntoView(*records_[heading].text, ScrollIntoViewAlignment::Start);
        }
    }

    // 스크롤 영역 밖이면 이미 보이는 것으로 본다(옮길 곳이 없다).
    return Result<void>::Success();
}

bool MarkdownView::HandleLink(const RichTextLink& link) noexcept {
    if (onLinkClicked_.IsBound() && onLinkClicked_.Execute(link)) {
        return true;
    }

    // "#조각"은 같은 문서의 제목이다(28.5절). 못 찾아도 처리한 것으로 끝낸다(LinkService의 NoScheme
    // 경고가 겹치지 않게 — ScrollToHeading이 경고를 남긴다).
    const StringView href = link.Href();
    if (!href.IsEmpty() && href.Data()[0] == '#') {
        (void)ScrollToHeading(href.SliceBytes(1, href.ByteCount() - 1));
        return true;
    }

    return false;
}

AccessibleRole MarkdownView::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

Text MarkdownView::DefaultAccessibleText() const noexcept {
    return Text::FromValue(document_ ? document_->AccessibleText() : StringView{});
}

Result<void> MarkdownView::TryAddChild(const SharedPtr<Element>&) noexcept {
    // 자식은 문서가 만든 블록 RichText뿐이다.
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<SharedPtr<RichText>> MarkdownView::MakeBlockText(const MarkdownDocument& document,
                                                        const MarkdownBlock& block) noexcept {
    const Span<const MarkdownBlock> blocks = document.Blocks();
    const usize index = static_cast<usize>(&block - blocks.Data());
    TextStyle style = textStyle_;
    if (HasAncestor(blocks, index, MarkdownBlockKind::Quote)) {
        style.color = style_.quoteText;
    }

    text::TextAlignment alignment = text::TextAlignment::Left;
    switch (block.kind) {
    case MarkdownBlockKind::Heading: {
        const usize level = block.level >= 1 && block.level <= MarkdownStyle::HeadingLevels
                                ? block.level
                                : MarkdownStyle::HeadingLevels;
        style.font.size *= style_.headingScale[level - 1];
        style.font.typeface = Typeface::Bold;
        break;
    }
    case MarkdownBlockKind::CodeBlock:
        style.font.typeface = Typeface::Mono;
        break;
    case MarkdownBlockKind::TableCell:
        alignment = CellAlignment(block.alignment);
        if (block.header) {
            style.font.typeface = style_.tableHeaderBold ? Typeface::Bold : style.font.typeface;
        }

        style.color =
            (block.header ? style_.tableHeaderText : style_.tableText).ValueOr(style.color);

        break;
    default:
        break;
    }

    auto made = SharedPtr<RichText>::TryMake(allocator_, allocator_, shaper_);
    if (!made) {
        return Result<SharedPtr<RichText>>::Failure(made.Error());
    }

    RichText& text = *made.Value();
    auto ready = text.Initialize(style);
    if (ready) {
        ready = text.Styles().Set(MarkdownStrikeStyle, {.strikeThrough = true});
    }

    // 인라인 코드는 기울임 짝이 없는 Mono라 기울임을 끈다(기울인 코드에서 경고가 나지 않게
    // — 28.2절).
    if (ready) {
        ready = text.Styles().Set(MarkdownCodeStyle, {.typeface = Typeface::Mono,
                                                      .italic = false,
                                                      .color = style_.inlineCodeText,
                                                      .highlight = style_.inlineCode,
                                                      .highlightRadius = style_.inlineCodeRadius});
    }

    for (usize i = 0; ready && i < decorators_.Size(); ++i) {
        ready = text.AddDecorator(decorators_[i]);
    }

    if (ready) {
        ready = text.SetLayoutOptions(0, alignment, true);
    }

    if (ready && style_.lineHeightScale != 1.0f && text.Label() != nullptr) {
        ready = text.Label()->SetParagraphStyle(
            {.lineHeightScale = style_.lineHeightScale, .centersLines = true}, {},
            LinearColor{0, 0, 0, 0});
    }

    // 이스케이프로 블록 마크업이 원문보다 커질 수 있어 상한을 넓힌다(" → &quot; 6배 등).
    if (ready) {
        ready = text.SetText(Text::FromValue(document.Markup(block)));
    }

    if (!ready) {
        return Result<SharedPtr<RichText>>::Failure(ready.Error());
    }

    if (block.kind == MarkdownBlockKind::CodeBlock) {
        ColorizeCodeBlock(text, document.Language(block));
    }

    text.SetOnLinkClicked(RichText::LinkClickedHandler::CreateLambda(
        [this](const RichTextLink& link) noexcept { return HandleLink(link); }));
    text.SetSelectable(selectable_);
    text.SetSelectionTabStop(false);
    text.SetPlatform(platform_);
    return Result<SharedPtr<RichText>>::Success(Move(made.Value()));
}

void MarkdownView::ColorizeCodeBlock(RichText& text, StringView language) noexcept {
    if (!codeColorizer_.IsBound() || language.IsEmpty()) {
        return;
    }

    Array<RichTextColorRange> colors(allocator_);
    auto colored = codeColorizer_.Execute(language, text.GetPlainText(), colors);
    if (colored) {
        colored = text.SetColorRanges(colors.View());
    }

    // 색은 꾸밈이라 못 입혀도 글은 보인다.
    if (!colored) {
        Log::Warning(LogMarkdownView, "A code block could not be colored: {Error}",
                     ErrorCodeName(colored.Error()));
    }
}

usize MarkdownView::CountKeptBlocks(const MarkdownDocument& document) const noexcept {
    const Span<const MarkdownBlock> blocks = document.Blocks();
    const Span<const MarkdownBlock> shown = document_->Blocks();
    usize kept = 0;
    while (kept < blocks.Size() && kept < records_.Size()) {
        const MarkdownBlock& now = blocks[kept];
        const MarkdownBlock& old = shown[kept];
        // 부모가 같으면 인용 안인지도 같다(앞쪽 블록은 모두 같다).
        const bool same = now.kind == old.kind && now.parent == old.parent &&
                          now.level == old.level && now.ordered == old.ordered &&
                          now.task == old.task && now.header == old.header &&
                          now.delimiter == old.delimiter && now.number == old.number &&
                          now.column == old.column && now.alignment == old.alignment &&
                          document.Markup(now) == document_->Markup(old) &&
                          document.Language(now) == document_->Language(old);
        if (!same) {
            break;
        }

        ++kept;
    }

    return kept;
}

Result<SharedPtr<Button>> MarkdownView::MakeCopyButton(StringView code) noexcept {
    using Made = Result<SharedPtr<Button>>;
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto copied = SharedPtr<String>::TryMake(allocator_, allocator_);
    if (!button || !icon || !copied) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> made = copied.Value()->TryAppend(code);
    icon.Value()->SetDesiredSize(MarkdownCopyIconSize);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    if (made) {
        made = icon.Value()->SetStyleBrush(
            StyleBrush::Svg(icons::Copy, MarkdownCopyIconSize, ThemeSlot::Foreground));
    }

    if (made) {
        made = button.Value()->Construct(
            {.content = icon.Value(),
             .horizontalAlignment = StackAlignment::Center,
             .verticalAlignment = StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda(
                 [text = copied.Value(), write = platform_.writeClipboardText]() noexcept {
                     if (auto written = write(text->View()); !written) {
                         Log::Warning(LogMarkdownView, "The code could not be copied: {Error}",
                                      ErrorCodeName(written.Error()));
                     }
                 })});
    }

    if (made) {
        made = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    constexpr TextLiteral CopyText = Loc("UiFramework.Markdown.CopyCode", "Copy code");
    if (made) {
        made = button.Value()->SetAccessibility(CopyText, {}, AccessibleBehavior::Custom,
                                                AccessibleBehavior::Auto, false);
    }

    if (made) {
        made = SetTextToolTip(*button.Value(), allocator_, shaper_, CopyText);
    }

    return made ? Move(button) : Made::Failure(made.Error());
}

Result<SharedPtr<Element>> MarkdownView::MakeTableFooter(const MarkdownDocument& document,
                                                         usize table, usize end) noexcept {
    Array<StringView> links(allocator_);
    for (const MarkdownLink& link : document.Links()) {
        if (link.block <= table || link.block >= end) {
            continue;
        }

        if (auto added = links.TryPushBack(document.Href(link)); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return tableFooter_.Execute(links.View());
}

Result<void> MarkdownView::BuildRecords(const MarkdownDocument& document, usize kept,
                                        Array<BlockRecord>& records) noexcept {
    const Span<const MarkdownBlock> blocks = document.Blocks();
    if (auto sized = records.TryResize(blocks.Size()); !sized) {
        return sized;
    }

    // 하위 트리 끝: 문서는 연 순서(부모가 앞)라 뒤에서부터 부모의 끝을 넓힌다.
    for (usize i = 0; i < blocks.Size(); ++i) {
        records[i].subtreeEnd = i + 1;
    }

    for (usize i = blocks.Size(); i > 0; --i) {
        const usize parent = blocks[i - 1].parent;
        if (parent != MarkdownDocument::NoParent &&
            records[parent].subtreeEnd < records[i - 1].subtreeEnd) {
            records[parent].subtreeEnd = records[i - 1].subtreeEnd;
        }
    }

    for (usize i = 0; i < kept; ++i) {
        records[i].text = records_[i].text;
        records[i].marker = records_[i].marker;
        records[i].copy = records_[i].copy;
    }

    for (usize i = 0; tableFooter_.IsBound() && i < blocks.Size(); ++i) {
        if (blocks[i].kind != MarkdownBlockKind::Table) {
            continue;
        }

        // 뒤에 줄이 더 붙은 표는 다시 만든다.
        const usize end = records[i].subtreeEnd;
        if (end <= kept && end == records_[i].subtreeEnd) {
            records[i].footer = records_[i].footer;
            continue;
        }

        auto footer = MakeTableFooter(document, i, end);
        if (!footer) {
            return Result<void>::Failure(footer.Error());
        }

        records[i].footer = Move(footer.Value());
    }

    for (usize i = kept; i < blocks.Size(); ++i) {
        const MarkdownBlock& block = blocks[i];
        if (block.kind == MarkdownBlockKind::CodeBlock && copiesCode_ &&
            platform_.writeClipboardText != nullptr) {
            auto copy = MakeCopyButton(document.Plain(block));
            if (!copy) {
                return Result<void>::Failure(copy.Error());
            }

            records[i].copy = Move(copy.Value());
        }

        if (IsTextBlock(block.kind)) {
            auto text = MakeBlockText(document, block);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            records[i].text = Move(text.Value());
        }

        // 순서 목록 항목의 번호 표지다(순서 없는 표지·체크 상자는 도형으로 그린다).
        if (block.kind == MarkdownBlockKind::ListItem && block.ordered && !block.task &&
            block.parent != MarkdownDocument::NoParent) {
            StringBuilder<> number(allocator_);
            auto formatted =
                number.TryAppendFormat("{}{}", block.number, blocks[block.parent].delimiter);
            auto marker = SharedPtr<RichText>::TryMake(allocator_, allocator_, shaper_);
            Text label = Text::FromValue(number.View());
            if (!formatted || !marker) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            auto ready = marker.Value()->Initialize(textStyle_);
            if (ready) {
                ready = marker.Value()->SetText(label);
            }

            if (!ready) {
                return ready;
            }

            records[i].marker = Move(marker.Value());
        }
    }

    return Result<void>::Success();
}

Result<void> MarkdownView::AttachRecord(const BlockRecord& record) noexcept {
    const SharedPtr<Element> children[] = {record.text, record.marker, record.copy, record.footer};
    for (const SharedPtr<Element>& child : children) {
        // 앞 화면에서 그대로 쓰는 것은 이미 붙어 있다.
        if (!child || child->Parent() == this) {
            continue;
        }

        if (auto added = Element::TryAddChild(child); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void MarkdownView::DetachRecord(const BlockRecord& record, const BlockRecord* shared) noexcept {
    const Element* const kept[] = {shared != nullptr ? shared->text.Get() : nullptr,
                                   shared != nullptr ? shared->marker.Get() : nullptr,
                                   shared != nullptr ? shared->copy.Get() : nullptr,
                                   shared != nullptr ? shared->footer.Get() : nullptr};
    const SharedPtr<Element> children[] = {record.text, record.marker, record.copy, record.footer};
    for (usize index = 0; index < sizeof(children) / sizeof(children[0]); ++index) {
        const SharedPtr<Element>& child = children[index];
        if (child && child.Get() != kept[index] && child->Parent() == this) {
            (void)Element::RemoveChild(*child);
        }
    }
}

Result<void> MarkdownView::Rebuild(StringView markdown, bool keepsBlocks) noexcept {
    // 새 문서와 블록 요소를 모두 만든 뒤 바꿔 끼운다(실패하면 앞 화면 그대로 — 28.4절).
    if (auto parsed = staging_->Parse(markdown); !parsed) {
        return parsed;
    }

    const usize kept = keepsBlocks && !blocksStale_ ? CountKeptBlocks(*staging_) : 0;
    Array<BlockRecord> records(allocator_);
    if (auto built = BuildRecords(*staging_, kept, records); !built) {
        Log::Warning(LogMarkdownView, "Markdown blocks could not be built: {Error}",
                     ErrorCodeName(built.Error()));
        return built;
    }

    // 새 블록을 모두 붙인 뒤에 앞 블록을 뗀다 — 붙이다 실패하면 새로 붙인 것만 떼고 앞 화면
    // 그대로다.
    usize tried = 0;
    Result<void> added = Result<void>::Success();
    for (; added && tried < records.Size(); ++tried) {
        added = AttachRecord(records[tried]);
    }

    if (!added) {
        for (usize i = 0; i < tried; ++i) {
            DetachRecord(records[i], i < kept ? &records_[i] : nullptr);
        }

        Log::Warning(LogMarkdownView, "Markdown blocks could not be attached: {Error}",
                     ErrorCodeName(added.Error()));
        return added;
    }

    for (usize i = 0; i < records_.Size(); ++i) {
        DetachRecord(records_[i], i < kept ? &records[i] : nullptr);
    }

    UniquePtr<MarkdownDocument> previous = Move(document_);
    document_ = Move(staging_);
    staging_ = Move(previous);
    records_ = Move(records);
    blocksStale_ = false;
    // 앞서 놓인 폭에서 다시 잰다. 줄바꿈 없는 크기로 한 프레임을 보내면 글이 덧붙을 때마다 스크롤
    // 범위가 튄다.
    if (arrangedWidth_ > 0) {
        const Vec2 size = LayoutBlocks(arrangedWidth_, false);
        arrangedSize_ = {math::Min(size.x, arrangedWidth_), size.y};
    }

    InvalidateLayout();
    return Result<void>::Success();
}

} // namespace rocks::ui
