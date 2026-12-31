// md4c 콜백을 MarkdownDocument로 바꾼다(Docs/Design/UiToolkit 28.1·28.2절). 블록 열고 닫기는
// 스택으로 짝짓고, 글자 블록의 글은 한 버퍼에 마크업(이스케이프)과 평문(접근·slug)으로 모은다.
#include <UiFramework/Text/Markdown/MarkdownDocument.h>

#include "MarkdownInline.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Text/RichText/RichTextEscape.h>
#include <md4c.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMarkdown{"UiFramework.Markdown"};
// md4c 방언이다(28.1절 — GitHub 표·취소선·작업 목록·자동 링크, 공백 줄이기. 원문 HTML은 인식만 하고
// 해석하지 않는다).
constexpr unsigned MarkdownParserFlags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH |
                                         MD_FLAG_TASKLISTS | MD_FLAG_PERMISSIVEAUTOLINKS |
                                         MD_FLAG_COLLAPSEWHITESPACE;
// 앞 BOM(U+FEFF)의 UTF-8이다.
constexpr StringView MarkdownByteOrderMark = "\xEF\xBB\xBF";
// 아이콘 그림 스킴과 잘린 문서 끝 표지다.
constexpr StringView MarkdownIconScheme = "icon:";
constexpr StringView MarkdownTruncatedMarkup = "<Muted>\xE2\x80\xA6</>";
constexpr StringView MarkdownTruncatedPlain = "\xE2\x80\xA6";
// 원문 HTML 중 해석하는 둘이다: 주석은 숨기고 <br>은 강제 줄바꿈이다.
constexpr StringView MarkdownHtmlCommentStart = "<!--";
constexpr StringView MarkdownHtmlCommentEnd = "-->";
constexpr StringView MarkdownBreakTags[] = {"<br>", "<br/>", "<br />"};
// 콜백이 멈출 때 md4c에 돌려주는 값이다(음수여야 멈춘다 — md4c.c 410행).
constexpr int MarkdownAbort = -1;
// 경고하는 지원하지 않는 그림 src 수 상한이다.
constexpr usize MarkdownMaxImageWarnings = 16;

} // namespace

// md4c 콜백의 문맥이다(MarkdownDocument의 friend — 성공하면 결과를 문서로 옮긴다).
class MarkdownBuilder {
public:
    MarkdownBuilder(Allocator& allocator, MarkdownDocument::ImageResolver& resolver) noexcept
        : blocks_(allocator), links_(allocator), storage_(allocator), accessible_(allocator),
          open_(allocator), spans_(allocator), slugs_(allocator), slugBases_(allocator),
          warnedImages_(allocator), markup_(allocator), plain_(allocator), alt_(allocator),
          imageSource_(allocator), scratch_(allocator), resolver_(resolver), allocator_(allocator) {
    }

    Result<void> Run(StringView markdown) noexcept {
        MD_PARSER parser{};
        parser.flags = MarkdownParserFlags;
        parser.enter_block = &MarkdownBuilder::EnterBlock;
        parser.leave_block = &MarkdownBuilder::LeaveBlock;
        parser.enter_span = &MarkdownBuilder::EnterSpan;
        parser.leave_span = &MarkdownBuilder::LeaveSpan;
        parser.text = &MarkdownBuilder::TextCallback;
        parser.debug_log = &MarkdownBuilder::DebugLog;
        const int result =
            md_parse(markdown.Data(), static_cast<MD_SIZE>(markdown.ByteCount()), &parser, this);
        if (result != 0 || error_ != ErrorCode::None) {
            const ErrorCode error = error_ != ErrorCode::None ? error_ : ErrorCode::OutOfMemory;
            Log::Warning(LogMarkdown, "Markdown could not be parsed: {Error}",
                         ErrorCodeName(error));
            return Result<void>::Failure(error);
        }

        if (truncated_) {
            auto added = AddTruncatedMarker();
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    void MoveInto(MarkdownDocument& document) noexcept {
        document.blocks_ = Move(blocks_);
        document.links_ = Move(links_);
        document.storage_ = Move(storage_);
        document.accessible_ = Move(accessible_);
        document.truncated_ = truncated_;
    }

private:
    // 열린 md4c 블록 하나다: 우리 블록 번호(없으면 MaxSize — DOC·THEAD·TBODY·상한 넘은 블록)와 글을
    // 받는 글자 블록인지다.
    struct OpenBlock {
        usize block = MaxSize;
        bool text = false;
    };

    static bool IsBlank(StringView text) noexcept {
        for (usize i = 0; i < text.ByteCount(); ++i) {
            const char c = text.Data()[i];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                return false;
            }
        }

        return true;
    }

    static MarkdownBuilder& Self(void* userdata) noexcept {
        return *static_cast<MarkdownBuilder*>(userdata);
    }

    static int EnterBlock(MD_BLOCKTYPE type, void* detail, void* userdata) noexcept {
        return Self(userdata).OnEnterBlock(type, detail);
    }

    static int LeaveBlock(MD_BLOCKTYPE type, void*, void* userdata) noexcept {
        return Self(userdata).OnLeaveBlock(type);
    }

    static int EnterSpan(MD_SPANTYPE type, void* detail, void* userdata) noexcept {
        return Self(userdata).OnEnterSpan(type, detail);
    }

    static int LeaveSpan(MD_SPANTYPE type, void*, void* userdata) noexcept {
        return Self(userdata).OnLeaveSpan(type);
    }

    static int TextCallback(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size,
                            void* userdata) noexcept {
        return Self(userdata).OnText(type, StringView(text, size));
    }

    static void DebugLog(const char* message, void*) noexcept {
        // 성공한 파싱에서도 오는 알림(예 열이 너무 많은 표를 문단으로 바꿈)이라 늘 남긴다.
        Log::Warning(LogMarkdown, "md4c: {Message}", StringView(message));
    }

    // 실패를 기록하고 md4c를 멈춘다.
    int Fail(ErrorCode error) noexcept {
        if (error_ == ErrorCode::None) {
            error_ = error;
        }

        return MarkdownAbort;
    }

    int Check(const Result<void>& result) noexcept {
        return result ? 0 : Fail(result.Error());
    }

    usize InnermostBlock() const noexcept {
        for (usize i = open_.Size(); i > 0; --i) {
            if (open_[i - 1].block != MaxSize) {
                return open_[i - 1].block;
            }
        }

        return MarkdownDocument::NoParent;
    }

    // 새 블록을 만든다. 상한을 넘으면 MaxSize이고 잘림을 표시한다(경고 한 번).
    usize AddBlock(MarkdownBlockKind kind) noexcept {
        const bool cell = kind == MarkdownBlockKind::TableCell;
        if (blocks_.Size() >= MarkdownDocument::MaxMarkdownBlocks ||
            (cell && cells_ >= MarkdownDocument::MaxMarkdownTableCells)) {
            if (!truncated_) {
                Log::Warning(LogMarkdown,
                             "Markdown has more than {Blocks} blocks or {Cells} table cells; the "
                             "rest is not shown",
                             MarkdownDocument::MaxMarkdownBlocks,
                             MarkdownDocument::MaxMarkdownTableCells);
            }

            truncated_ = true;
            return MaxSize;
        }

        MarkdownBlock block;
        block.kind = kind;
        block.parent = InnermostBlock();
        if (block.parent != MarkdownDocument::NoParent) {
            const MarkdownBlock& parent = blocks_[block.parent];
            const bool nests =
                parent.kind == MarkdownBlockKind::Quote || parent.kind == MarkdownBlockKind::List;
            block.depth = parent.depth;
            if (nests && block.depth < MarkdownDocument::MaxMarkdownDepth) {
                ++block.depth;
            }
        }

        if (auto added = blocks_.TryPushBack(block); !added) {
            (void)Fail(added.Error());
            return MaxSize;
        }

        cells_ += cell ? 1 : 0;
        return blocks_.Size() - 1;
    }

    int Push(usize block, bool text) noexcept {
        if (text) {
            markup_.Clear();
            plain_.Clear();
            column_ = 0;
            // 새 글자 블록은 앞 블록의 HTML 주석 상태를 잇지 않는다.
            inHtmlComment_ = false;
        }

        return Check(open_.TryPushBack({block, text && block != MaxSize}));
    }

    // 빽빽한 목록 항목이 P 없이 보낸 글을 받는 암시 문단을 닫는다.
    int CloseImplicitParagraph() noexcept {
        if (!implicitOpen_) {
            return 0;
        }

        implicitOpen_ = false;
        const OpenBlock open = open_[open_.Size() - 1];
        (void)open_.TryPopBack();
        return FinishTextBlock(open.block, MarkdownBlockKind::Paragraph);
    }

    int OnEnterBlock(MD_BLOCKTYPE type, void* detail) noexcept {
        if (int closed = CloseImplicitParagraph(); closed != 0) {
            return closed;
        }

        switch (type) {
        case MD_BLOCK_DOC:
        case MD_BLOCK_THEAD:
        case MD_BLOCK_TBODY: {
            inHead_ = type == MD_BLOCK_THEAD;
            return Push(MaxSize, false);
        }
        case MD_BLOCK_QUOTE:
            return Push(AddBlock(MarkdownBlockKind::Quote), false);
        case MD_BLOCK_UL:
        case MD_BLOCK_OL: {
            const usize block = AddBlock(MarkdownBlockKind::List);
            if (block != MaxSize) {
                MarkdownBlock& list = blocks_[block];
                list.ordered = type == MD_BLOCK_OL;
                if (list.ordered) {
                    const auto* ordered = static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
                    list.start = ordered->start;
                    list.delimiter = ordered->mark_delimiter;
                    list.tight = ordered->is_tight != 0;
                } else {
                    const auto* bullet = static_cast<const MD_BLOCK_UL_DETAIL*>(detail);
                    list.delimiter = bullet->mark;
                    list.tight = bullet->is_tight != 0;
                }
            }

            return Push(block, false);
        }
        case MD_BLOCK_LI: {
            const usize parent = InnermostBlock();
            const usize block = AddBlock(MarkdownBlockKind::ListItem);
            if (block != MaxSize && parent != MarkdownDocument::NoParent &&
                blocks_[parent].kind == MarkdownBlockKind::List) {
                MarkdownBlock& list = blocks_[parent];
                MarkdownBlock& item = blocks_[block];
                const auto* li = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                item.ordered = list.ordered;
                item.number = list.start + list.number;
                ++list.number;
                item.task = li->is_task != 0;
                item.checked = item.task && (li->task_mark == 'x' || li->task_mark == 'X');
            }

            return Push(block, false);
        }
        case MD_BLOCK_HR: {
            const usize block = AddBlock(MarkdownBlockKind::ThematicBreak);
            return Push(block, false);
        }
        case MD_BLOCK_H: {
            const usize block = AddBlock(MarkdownBlockKind::Heading);
            if (block != MaxSize) {
                blocks_[block].level =
                    static_cast<uint8>(static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level);
            }

            return Push(block, true);
        }
        case MD_BLOCK_CODE: {
            const usize block = AddBlock(MarkdownBlockKind::CodeBlock);
            if (block != MaxSize) {
                const auto* code = static_cast<const MD_BLOCK_CODE_DETAIL*>(detail);
                scratch_.Clear();
                if (int decoded = Check(AppendAttribute(scratch_, code->lang)); decoded != 0) {
                    return decoded;
                }

                MarkdownBlock& value = blocks_[block];
                value.languageOffset = storage_.View().ByteCount();
                value.languageLength = scratch_.ByteCount();
                if (int stored = Check(storage_.TryAppend(scratch_.View())); stored != 0) {
                    return stored;
                }
            }

            return Push(block, true);
        }
        case MD_BLOCK_HTML:
        case MD_BLOCK_P: {
            const int pushed = Push(AddBlock(MarkdownBlockKind::Paragraph), true);
            inHtmlBlock_ = type == MD_BLOCK_HTML;
            return pushed;
        }
        case MD_BLOCK_TABLE: {
            const usize block = AddBlock(MarkdownBlockKind::Table);
            if (block != MaxSize) {
                blocks_[block].columns =
                    static_cast<const MD_BLOCK_TABLE_DETAIL*>(detail)->col_count;
            }

            return Push(block, false);
        }
        case MD_BLOCK_TR: {
            const usize block = AddBlock(MarkdownBlockKind::TableRow);
            if (block != MaxSize) {
                blocks_[block].header = inHead_;
            }

            rowCells_ = 0;
            return Push(block, false);
        }
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            const usize block = AddBlock(MarkdownBlockKind::TableCell);
            if (block != MaxSize) {
                MarkdownBlock& cell = blocks_[block];
                cell.column = rowCells_;
                cell.header = type == MD_BLOCK_TH;
                switch (static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align) {
                case MD_ALIGN_LEFT:
                    cell.alignment = MarkdownAlignment::Left;
                    break;
                case MD_ALIGN_CENTER:
                    cell.alignment = MarkdownAlignment::Center;
                    break;
                case MD_ALIGN_RIGHT:
                    cell.alignment = MarkdownAlignment::Right;
                    break;
                default:
                    cell.alignment = MarkdownAlignment::Default;
                    break;
                }
            }

            ++rowCells_;
            return Push(block, true);
        }
        }

        return Push(MaxSize, false);
    }

    int OnLeaveBlock(MD_BLOCKTYPE type) noexcept {
        if (int closed = CloseImplicitParagraph(); closed != 0) {
            return closed;
        }

        if (open_.IsEmpty()) {
            return Fail(ErrorCode::InvalidArgument);
        }

        const OpenBlock open = open_[open_.Size() - 1];
        (void)open_.TryPopBack();
        if (type == MD_BLOCK_THEAD) {
            inHead_ = false;
        }

        if (!open.text) {
            return 0;
        }

        const MarkdownBlockKind kind = blocks_[open.block].kind;

        // HTML 블록이 끝나면 닫히지 않은 주석 상태도 끝난다(컨테이너가 블록을 끝낸 경우 — 뒤 글이
        // 숨지 않게).
        if (type == MD_BLOCK_HTML) {
            inHtmlBlock_ = false;
            inHtmlComment_ = false;
        }

        // 해석하지 않은 HTML 블록이 주석뿐이면(공백만 남음) 블록을 남기지 않는다.
        if (type == MD_BLOCK_HTML && IsBlank(plain_.View()) && open.block + 1 == blocks_.Size()) {
            (void)blocks_.TryPopBack();
            return 0;
        }

        // 코드·HTML 블록은 md4c가 줄마다 붙인 끝 줄바꿈 하나를 뗀다.
        return FinishTextBlock(open.block, kind, type == MD_BLOCK_CODE || type == MD_BLOCK_HTML);
    }

    // 모은 글을 저장소로 옮긴다. 코드 블록은 md4c가 줄마다 붙인 끝 줄바꿈 하나를 뗀다(4737행).
    int FinishTextBlock(usize index, MarkdownBlockKind kind, bool code = false) noexcept {
        StringView markup = markup_.View();
        StringView plain = plain_.View();
        if (code && !markup.IsEmpty() && markup.Data()[markup.ByteCount() - 1] == '\n') {
            markup = markup.SliceBytes(0, markup.ByteCount() - 1);
        }

        if (code && !plain.IsEmpty() && plain.Data()[plain.ByteCount() - 1] == '\n') {
            plain = plain.SliceBytes(0, plain.ByteCount() - 1);
        }

        MarkdownBlock& block = blocks_[index];
        block.markupOffset = storage_.View().ByteCount();
        block.markupLength = markup.ByteCount();
        auto stored = storage_.TryAppend(markup);
        block.plainOffset = storage_.View().ByteCount();
        block.plainLength = plain.ByteCount();
        if (stored) {
            stored = storage_.TryAppend(plain);
        }

        if (stored && !accessible_.IsEmpty()) {
            stored = accessible_.TryAppend("\n");
        }

        if (stored) {
            stored = accessible_.TryAppend(plain);
        }

        if (stored && kind == MarkdownBlockKind::Heading) {
            stored = StoreSlug(block, plain);
        }

        markup_.Clear();
        plain_.Clear();
        return Check(stored);
    }

    // GitHub식 slug를 만들어 저장한다(같은 이름은 -1, -2… — 그 이름이 이미 있으면 다음 수).
    Result<void> StoreSlug(MarkdownBlock& block, StringView plain) noexcept {
        scratch_.Clear();
        if (auto made = markdown::AppendSlug(scratch_, plain); !made) {
            return made;
        }

        // base마다 다음 접미사를 기억한다(github-slugger occurrences — 같은 제목이 반복돼도 후보를
        // 처음부터 다시 세지 않는다).
        SlugBase* entry = nullptr;
        for (SlugBase& candidate : slugBases_) {
            if (candidate.base.View() == scratch_.View()) {
                entry = &candidate;
                break;
            }
        }

        if (!entry) {
            SlugBase added(allocator_);
            if (auto copied = added.base.TryAssign(scratch_.View()); !copied) {
                return copied;
            }

            if (auto pushed = slugBases_.TryPushBack(Move(added)); !pushed) {
                return pushed;
            }

            entry = &slugBases_[slugBases_.Size() - 1];
        }

        for (;;) {
            const uint32 suffix = entry->next++;
            if (suffix > 0) {
                scratch_.Clear();
                auto formatted = scratch_.TryAppend(entry->base.View());
                if (formatted) {
                    formatted = scratch_.TryAppendFormat("-{}", suffix);
                }

                if (!formatted) {
                    return formatted;
                }
            }

            bool used = false;
            for (const String& slug : slugs_) {
                used = used || slug.View() == scratch_.View();
            }

            if (!used) {
                break;
            }
        }

        String copy(allocator_);
        if (auto assigned = copy.TryAssign(scratch_.View()); !assigned) {
            return assigned;
        }

        if (auto added = slugs_.TryPushBack(Move(copy)); !added) {
            return added;
        }

        block.slugOffset = storage_.View().ByteCount();
        block.slugLength = scratch_.ByteCount();
        return storage_.TryAppend(scratch_.View());
    }

    // 글을 받을 글자 블록이 열려 있는지 본다. 빽빽한 목록 항목이면 암시 문단을 연다.
    int EnsureTextBlock(bool& ready) noexcept {
        ready = false;
        if (!open_.IsEmpty() && open_[open_.Size() - 1].text) {
            ready = true;
            return 0;
        }

        // 가장 안쪽에 열린 md4c 블록이 목록 항목 자신일 때만이다(빽빽한 목록 — P가 생략됐다).
        if (open_.IsEmpty()) {
            return 0;
        }

        const usize top = open_[open_.Size() - 1].block;
        if (top == MaxSize || blocks_[top].kind != MarkdownBlockKind::ListItem) {
            return 0;
        }

        const usize block = AddBlock(MarkdownBlockKind::Paragraph);
        if (block == MaxSize) {
            return 0;
        }

        blocks_[block].tight = true;
        implicitOpen_ = true;
        if (int pushed = Push(block, true); pushed != 0) {
            return pushed;
        }

        ready = true;
        return 0;
    }

    int OnEnterSpan(MD_SPANTYPE type, void* detail) noexcept {
        bool ready = false;
        if (int ensured = EnsureTextBlock(ready); ensured != 0 || !ready) {
            return ensured != 0 ? ensured : Check(spans_.TryPushBack(false));
        }

        // 그림 alt 안의 span은 마크업을 버린다(평문 alt — md4c-html 434–508행과 같다).
        if (imageDepth_ > 0) {
            if (type == MD_SPAN_IMG) {
                ++imageDepth_;
            }

            return Check(spans_.TryPushBack(false));
        }

        StringView open;
        switch (type) {
        case MD_SPAN_EM:
            open = "<Italic>";
            break;
        case MD_SPAN_STRONG:
            open = "<Bold>";
            break;
        case MD_SPAN_CODE:
            open = "<Code>";
            break;
        case MD_SPAN_DEL:
            open = "<Strike>";
            break;
        case MD_SPAN_A:
            return OpenLink(*static_cast<const MD_SPAN_A_DETAIL*>(detail));
        case MD_SPAN_IMG: {
            imageDepth_ = 1;
            alt_.Clear();
            imageSource_.Clear();
            const auto* image = static_cast<const MD_SPAN_IMG_DETAIL*>(detail);
            if (int decoded = Check(AppendAttribute(imageSource_, image->src)); decoded != 0) {
                return decoded;
            }

            return Check(spans_.TryPushBack(false));
        }
        default:
            return Check(spans_.TryPushBack(false));
        }

        auto appended = markup_.TryAppend(open);
        if (appended) {
            appended = spans_.TryPushBack(true);
        }

        return Check(appended);
    }

    // 링크를 연다: href를 풀이·percent-encoding한다. 빈 href는 링크 없이 글만 넣는다.
    int OpenLink(const MD_SPAN_A_DETAIL& link) noexcept {
        scratch_.Clear();
        if (int decoded = Check(AppendAttribute(scratch_, link.href)); decoded != 0) {
            return decoded;
        }

        if (scratch_.ByteCount() == 0) {
            return Check(spans_.TryPushBack(false));
        }

        StringBuilder<> encoded(allocator_);
        auto made = markdown::AppendPercentEncoded(encoded, scratch_.View());
        if (made) {
            made = markup_.TryAppend("<a href=\"");
        }

        if (made) {
            made = AppendRichTextEscaped(markup_, encoded.View());
        }

        if (made) {
            made = markup_.TryAppend("\">");
        }

        if (made) {
            made = links_.TryPushBack({.block = open_[open_.Size() - 1].block,
                                       .hrefOffset = storage_.View().ByteCount(),
                                       .hrefLength = encoded.View().ByteCount()});
        }

        if (made) {
            made = storage_.TryAppend(encoded.View());
        }

        if (made) {
            made = spans_.TryPushBack(true);
        }

        return Check(made);
    }

    int OnLeaveSpan(MD_SPANTYPE type) noexcept {
        if (spans_.IsEmpty()) {
            return Fail(ErrorCode::InvalidArgument);
        }

        const bool close = spans_[spans_.Size() - 1];
        (void)spans_.TryPopBack();
        if (type == MD_SPAN_IMG && imageDepth_ > 0) {
            --imageDepth_;
            return imageDepth_ == 0 ? EmitImage() : 0;
        }

        return close ? Check(markup_.TryAppend("</>")) : 0;
    }

    // 그림을 넣는다: icon: 스킴은 엔진 아이콘, 그 밖은 앱 해석기 또는 Muted alt(src마다 경고 한
    // 번).
    int EmitImage() noexcept {
        const StringView source = imageSource_.View();
        const StringView alt = alt_.View();
        auto appended = plain_.TryAppend(alt);
        if (source.StartsWith(MarkdownIconScheme, StringComparison::IgnoreAsciiCase)) {
            const StringView path =
                source.SliceBytes(MarkdownIconScheme.ByteCount(),
                                  source.ByteCount() - MarkdownIconScheme.ByteCount());
            if (markdown::IsIconPath(path)) {
                if (appended) {
                    appended = markup_.TryAppend("<icon src=\"");
                }

                if (appended) {
                    appended = AppendRichTextEscaped(markup_, path);
                }

                if (appended) {
                    appended = markup_.TryAppend("\" alt=\"");
                }

                if (appended) {
                    appended = AppendRichTextEscaped(markup_, alt);
                }

                if (appended) {
                    appended = markup_.TryAppend("\"/>");
                }

                return Check(appended);
            }

            Log::Warning(LogMarkdown,
                         "Markdown icon path {Path} is not valid; showing its alt text", path);
        } else if (resolver_.IsBound()) {
            String resolved(allocator_);
            if (resolver_.Execute(source, alt, resolved)) {
                if (appended) {
                    appended = markup_.TryAppend(resolved.View());
                }

                return Check(appended);
            }
        }

        if (!source.StartsWith(MarkdownIconScheme, StringComparison::IgnoreAsciiCase)) {
            WarnImageOnce(source);
        }

        if (appended) {
            appended = markup_.TryAppend("<Muted>");
        }

        if (appended) {
            appended = AppendRichTextEscaped(markup_, alt);
        }

        if (appended) {
            appended = markup_.TryAppend("</>");
        }

        return Check(appended);
    }

    // src마다 한 번 경고한다. 경고한 src가 상한을 넘으면 더 세지 않고 한 번만 알린다(그림 수만 개인
    // 원문에서 검색·로그가 폭증하지 않게).
    void WarnImageOnce(StringView source) noexcept {
        for (const String& seen : warnedImages_) {
            if (seen.View() == source) {
                return;
            }
        }

        if (warnedImages_.Size() >= MarkdownMaxImageWarnings) {
            if (!imageWarningsCapped_) {
                imageWarningsCapped_ = true;
                Log::Warning(LogMarkdown,
                             "More than {Count} unsupported markdown images; the rest are not "
                             "reported",
                             MarkdownMaxImageWarnings);
            }

            return;
        }

        String copy(allocator_);
        if (copy.TryAssign(source)) {
            (void)warnedImages_.TryPushBack(Move(copy));
        }

        Log::Warning(LogMarkdown, "Markdown image {Source} is not supported; showing its alt text",
                     source);
    }

    int OnText(MD_TEXTTYPE type, StringView text) noexcept {
        // 그림 alt: 평문만 모은다(줄바꿈은 공백).
        if (imageDepth_ > 0) {
            switch (type) {
            case MD_TEXT_BR:
            case MD_TEXT_SOFTBR:
                return Check(alt_.TryAppendAscii(' '));
            case MD_TEXT_ENTITY:
                return Check(markdown::AppendEntity(alt_, text));
            case MD_TEXT_NULLCHAR:
                return Check(markdown::AppendEntity(alt_, "&#0;"));
            default:
                return Check(alt_.TryAppend(text));
            }
        }

        bool ready = false;
        if (int ensured = EnsureTextBlock(ready); ensured != 0 || !ready) {
            return ensured;
        }

        scratch_.Clear();
        Result<void> decoded = Result<void>::Success();
        switch (type) {
        case MD_TEXT_BR:
            decoded = scratch_.TryAppendAscii('\n');
            column_ = 0;
            break;
        case MD_TEXT_SOFTBR:
            decoded = scratch_.TryAppendAscii(' ');
            break;
        case MD_TEXT_ENTITY:
            decoded = markdown::AppendEntity(scratch_, text);
            break;
        case MD_TEXT_NULLCHAR:
            decoded = markdown::AppendEntity(scratch_, "&#0;");
            break;
        case MD_TEXT_HTML:
            return AppendHtml(text);
        default:
            // 일반·코드 글: 탭을 탭 정지까지 펼친다(28.2절).
            decoded = markdown::AppendExpandingTabs(scratch_, text, column_);
            break;
        }

        auto appended = Move(decoded);
        if (appended) {
            appended = AppendRichTextEscaped(markup_, scratch_.View());
        }

        if (appended) {
            appended = plain_.TryAppend(scratch_.View());
        }

        return Check(appended);
    }

    // 원문 HTML(28.1절): 주석은 숨기고, <br>은 강제 줄바꿈, 그 밖은 이스케이프한 글자다.
    int AppendHtml(StringView html) noexcept {
        // 주석은 한 덩이(인라인)로도, 줄마다(HTML 블록)도 온다 — 끝 "-->"까지 숨긴다.
        if (inHtmlComment_) {
            inHtmlComment_ =
                !html.Contains(MarkdownHtmlCommentEnd, StringComparison::CaseSensitive);
            return 0;
        }

        if (html.StartsWith(MarkdownHtmlCommentStart, StringComparison::CaseSensitive)) {
            inHtmlComment_ =
                !html.Contains(MarkdownHtmlCommentEnd, StringComparison::CaseSensitive);
            return 0;
        }

        for (const StringView tag : MarkdownBreakTags) {
            if (EqualsIgnoringAsciiCase(html, tag)) {
                auto appended = markup_.TryAppendAscii('\n');
                if (appended) {
                    appended = plain_.TryAppendAscii('\n');
                }

                column_ = 0;
                return Check(appended);
            }
        }

        // 인라인 HTML 안의 줄바꿈은 공백이다(soft break와 같다 — HTML 블록은 줄을 그대로 둔다).
        scratch_.Clear();
        auto appended = Result<void>::Success();
        if (inHtmlBlock_) {
            appended = scratch_.TryAppend(html);
        } else {
            for (usize i = 0; appended && i < html.ByteCount(); ++i) {
                const char c = html.Data()[i];
                appended = scratch_.TryAppendAscii(c == '\n' || c == '\r' ? ' ' : c);
            }
        }

        if (appended) {
            appended = AppendRichTextEscaped(markup_, scratch_.View());
        }

        if (appended) {
            appended = plain_.TryAppend(scratch_.View());
        }

        return Check(appended);
    }

    // md4c 속성(MD_ATTRIBUTE — NORMAL·ENTITY·NULLCHAR 조각)을 풀이해 붙인다. 값이 없으면 아무것도
    // 붙이지 않는다.
    static Result<void> AppendAttribute(StringBuilderBase& out,
                                        const MD_ATTRIBUTE& attribute) noexcept {
        if (attribute.text == nullptr || attribute.size == 0) {
            return Result<void>::Success();
        }

        for (usize i = 0; attribute.substr_offsets[i] < attribute.size; ++i) {
            const usize begin = attribute.substr_offsets[i];
            const usize end = attribute.substr_offsets[i + 1];
            const StringView piece(attribute.text + begin, end - begin);
            Result<void> appended = Result<void>::Success();
            switch (attribute.substr_types[i]) {
            case MD_TEXT_ENTITY:
                appended = markdown::AppendEntity(out, piece);
                break;
            case MD_TEXT_NULLCHAR:
                appended = markdown::AppendEntity(out, "&#0;");
                break;
            default:
                appended = out.TryAppend(piece);
                break;
            }

            if (!appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddTruncatedMarker() noexcept {
        MarkdownBlock block;
        block.kind = MarkdownBlockKind::Paragraph;
        block.markupOffset = storage_.View().ByteCount();
        block.markupLength = MarkdownTruncatedMarkup.ByteCount();
        auto stored = storage_.TryAppend(MarkdownTruncatedMarkup);
        block.plainOffset = storage_.View().ByteCount();
        block.plainLength = MarkdownTruncatedPlain.ByteCount();
        if (stored) {
            stored = storage_.TryAppend(MarkdownTruncatedPlain);
        }

        if (stored) {
            stored = blocks_.TryPushBack(block);
        }

        // 접근 글자에도 잘렸음을 남긴다.
        if (stored) {
            stored = accessible_.TryAppend(accessible_.IsEmpty() ? StringView{} : StringView("\n"));
        }

        if (stored) {
            stored = accessible_.TryAppend(MarkdownTruncatedPlain);
        }

        return stored;
    }

    Array<MarkdownBlock> blocks_;
    Array<MarkdownLink> links_;
    String storage_;
    String accessible_;
    Array<OpenBlock> open_;
    // 열린 span마다 닫을 때 "</>"를 붙일지다.
    Array<bool> spans_;
    Array<String> slugs_;
    // 제목 slug base마다 다음 접미사다(github-slugger occurrences).
    struct SlugBase {
        explicit SlugBase(Allocator& allocator) noexcept : base(allocator) {
        }

        String base;
        uint32 next = 0;
    };
    Array<SlugBase> slugBases_;
    Array<String> warnedImages_;
    StringBuilder<> markup_;
    StringBuilder<> plain_;
    StringBuilder<> alt_;
    StringBuilder<> imageSource_;
    StringBuilder<> scratch_;
    MarkdownDocument::ImageResolver& resolver_;
    Allocator& allocator_;
    ErrorCode error_ = ErrorCode::None;
    usize cells_ = 0;
    usize rowCells_ = 0;
    usize column_ = 0;
    uint32 imageDepth_ = 0;
    bool truncated_ = false;
    bool inHead_ = false;
    // 여러 줄 HTML 주석 안인지다(HTML 블록 글은 줄마다 온다).
    bool inHtmlComment_ = false;
    // 지금 글자 블록이 HTML 블록인지다(인라인 HTML만 줄바꿈을 공백으로 바꾼다).
    bool inHtmlBlock_ = false;
    bool imageWarningsCapped_ = false;
    bool implicitOpen_ = false;
};

Result<void> MarkdownDocument::Parse(StringView markdown) noexcept {
    if (markdown.StartsWith(MarkdownByteOrderMark, StringComparison::CaseSensitive)) {
        markdown = markdown.SliceBytes(MarkdownByteOrderMark.ByteCount(),
                                       markdown.ByteCount() - MarkdownByteOrderMark.ByteCount());
    }

    if (markdown.ByteCount() > MaxMarkdownBytes || !markdown.IsValidUtf8()) {
        Log::Warning(LogMarkdown,
                     "Markdown of {Bytes} bytes was refused (invalid UTF-8 or over {Limit})",
                     markdown.ByteCount(), MaxMarkdownBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MarkdownBuilder builder(allocator_, imageResolver_);
    if (auto built = builder.Run(markdown); !built) {
        return built;
    }

    builder.MoveInto(*this);
    return Result<void>::Success();
}

} // namespace rocks::ui
