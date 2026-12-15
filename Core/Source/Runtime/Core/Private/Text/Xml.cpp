#include <Core/Text/Xml.h>

#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

// XML 1.0 읽기·쓰기다(Core/Text/Xml.h). 되부름 없이 열린 요소 더미로 읽는다. 자리는 BOM 뒤
// 원문의 byte 위치를 줄 시작 표로 바꿔 낸다. 남이 준 파일을 읽으므로 요소마다 속성 수와 열린
// 네임스페이스 선언 수에 상한을 두어 비교가 커지지 않게 한다.
namespace rocks {

namespace {

constexpr StringView XmlBom = "\xEF\xBB\xBF";
constexpr StringView XmlCommentOpen = "<!--";
constexpr StringView XmlCommentClose = "-->";
constexpr StringView XmlCommentDashes = "--";
constexpr StringView XmlCdataOpen = "<![CDATA[";
constexpr StringView XmlCdataClose = "]]>";
constexpr StringView XmlDoctypeOpen = "<!DOCTYPE";
constexpr StringView XmlMarkupOpen = "<!";
constexpr StringView XmlEndTagOpen = "</";
constexpr StringView XmlPiOpen = "<?";
constexpr StringView XmlPiClose = "?>";
constexpr StringView XmlEmptyClose = "/>";
constexpr StringView XmlDeclarationName = "xml";
constexpr StringView XmlnsName = "xmlns";
constexpr StringView XmlnsPrefix = "xmlns:";
constexpr StringView XmlnsNamespaceUri = "http://www.w3.org/2000/xmlns/";
constexpr StringView XmlVersionName = "version";
constexpr StringView XmlVersionValue = "1.0";
constexpr StringView XmlEncodingName = "encoding";
constexpr StringView XmlEncodingValue = "UTF-8";
constexpr StringView XmlStandaloneName = "standalone";
constexpr StringView XmlStandaloneYes = "yes";
constexpr StringView XmlStandaloneNo = "no";
constexpr StringView XmlEchoCut = "...";
constexpr StringView XmlFormatSlot = "{}";

constexpr char XmlLess = '<';
constexpr char XmlGreater = '>';
constexpr char XmlAmpersand = '&';
constexpr char XmlSemicolon = ';';
constexpr char XmlHash = '#';
constexpr char XmlHexMark = 'x';
constexpr char XmlEquals = '=';
constexpr char XmlColon = ':';
constexpr char XmlDoubleQuote = '"';
constexpr char XmlSingleQuote = '\'';
constexpr char XmlSpace = ' ';
constexpr char XmlTab = '\t';
constexpr char XmlLineFeed = '\n';
constexpr char XmlCarriageReturn = '\r';
constexpr char XmlUnderscore = '_';
constexpr char XmlHyphen = '-';
constexpr char XmlDot = '.';
constexpr unsigned char XmlFirstNonAscii = 0x80;

// UTF-8 continuation byte(`10xxxxxx`)를 가리는 표지다(메시지 자르기).
constexpr unsigned char XmlContinuationMask = 0xC0;
constexpr unsigned char XmlContinuationBits = 0x80;

// XML 1.0 `Char`(2.2절)의 경계다.
constexpr char32_t XmlTabPoint = 0x09;
constexpr char32_t XmlLineFeedPoint = 0x0A;
constexpr char32_t XmlCarriageReturnPoint = 0x0D;
constexpr char32_t XmlFirstPrintablePoint = 0x20;
constexpr char32_t XmlFirstSurrogatePoint = 0xD800;
constexpr char32_t XmlLastSurrogatePoint = 0xDFFF;
constexpr char32_t XmlNotCharFirstPoint = 0xFFFE;
constexpr char32_t XmlNotCharSecondPoint = 0xFFFF;
constexpr char32_t XmlLastPoint = 0x10FFFF;

// 문자 참조의 진법과 한 글자 값이다.
constexpr uint32 XmlDecimalBase = 10;
constexpr uint32 XmlHexBase = 16;
constexpr uint32 XmlHexLetterValue = 10;

// 자리의 첫 행·열과 시작 태그의 `<` byte 수다(이름 자리).
constexpr uint32 XmlFirstLine = 1;
constexpr uint32 XmlFirstColumn = 1;
constexpr usize XmlTagOpenBytes = 1;

// 오류 메시지 조립 버퍼, 메시지에 넣는 원문 값의 상한, 문자 참조 UTF-8 버퍼의 크기다.
constexpr usize XmlMessageBytes = 128;
constexpr usize XmlEchoBytes = 64;
constexpr usize XmlCodePointBytes = 8;

// XML 선언의 의사 속성 차례다(version이 먼저, 나머지는 있으면 이 차례).
constexpr usize XmlVersionSlot = 0;
constexpr usize XmlEncodingSlot = 1;
constexpr usize XmlStandaloneSlot = 2;
constexpr usize XmlDeclarationSlots = 3;

// 미리 정한 엔티티 다섯이다(4.6절).
struct XmlEntity {
    StringView name;
    char value;
};

constexpr XmlEntity XmlEntities[] = {
    {"lt", XmlLess},          {"gt", XmlGreater},       {"amp", XmlAmpersand},
    {"apos", XmlSingleQuote}, {"quot", XmlDoubleQuote},
};

constexpr StringView XmlEscapedLess = "&lt;";
constexpr StringView XmlEscapedGreater = "&gt;";
constexpr StringView XmlEscapedAmpersand = "&amp;";
constexpr StringView XmlEscapedQuote = "&quot;";
constexpr StringView XmlEscapedTab = "&#9;";
constexpr StringView XmlEscapedLineFeed = "&#10;";
constexpr StringView XmlEscapedCarriageReturn = "&#13;";

bool XmlIsChar(char32_t point) noexcept {
    if (point == XmlTabPoint || point == XmlLineFeedPoint || point == XmlCarriageReturnPoint) {
        return true;
    }

    return point >= XmlFirstPrintablePoint && point <= XmlLastPoint &&
           (point < XmlFirstSurrogatePoint || point > XmlLastSurrogatePoint) &&
           point != XmlNotCharFirstPoint && point != XmlNotCharSecondPoint;
}

bool XmlIsSpace(char c) noexcept {
    return c == XmlSpace || c == XmlTab || c == XmlLineFeed || c == XmlCarriageReturn;
}

bool XmlIsAsciiLetter(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool XmlIsNameStart(char c) noexcept {
    return XmlIsAsciiLetter(c) || c == XmlUnderscore || c == XmlColon ||
           static_cast<unsigned char>(c) >= XmlFirstNonAscii;
}

bool XmlIsNameChar(char c) noexcept {
    return XmlIsNameStart(c) || (c >= '0' && c <= '9') || c == XmlHyphen || c == XmlDot;
}

// 문자 참조 숫자 한 자리의 값이다(그 진법의 숫자가 아니면 base).
uint32 XmlDigitValue(char c, uint32 base) noexcept {
    if (c >= '0' && c <= '9') {
        return uint32(c - '0');
    }

    if (base == XmlHexBase && c >= 'a' && c <= 'f') {
        return uint32(c - 'a') + XmlHexLetterValue;
    }

    if (base == XmlHexBase && c >= 'A' && c <= 'F') {
        return uint32(c - 'A') + XmlHexLetterValue;
    }

    return base;
}

// 메시지에 넣을 원문 값이다(XmlEchoBytes까지 — 글자 중간에서 자르지 않는다). cut은 잘랐는지다.
StringView XmlEcho(StringView value, bool& cut) noexcept {
    cut = value.ByteCount() > XmlEchoBytes;
    if (!cut) {
        return value;
    }

    usize length = XmlEchoBytes;
    while (length > 0 && (static_cast<unsigned char>(value.Data()[length]) & XmlContinuationMask) ==
                             XmlContinuationBits) {
        --length;
    }

    return value.SliceBytes(0, length);
}

// value가 잘못된 UTF-8이거나 `Char`가 아닌 글자를 담으면 거짓이다(쓰기 검사).
bool XmlCanHold(StringView value) noexcept {
    auto points = value.TryCodePoints();
    if (!points) {
        return false;
    }

    for (const char32_t point : points.Value()) {
        if (!XmlIsChar(point)) {
            return false;
        }
    }

    return true;
}

// value를 out에 쓴다. attribute면 `"`·탭·LF도 바꾼다.
Result<void> XmlAppendEscaped(StringBuilderBase& out, StringView value, bool attribute) noexcept {
    if (!XmlCanHold(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize start = 0;
    for (usize index = 0; index < value.ByteCount(); ++index) {
        StringView escaped;
        switch (value.Data()[index]) {
        case XmlAmpersand:
            escaped = XmlEscapedAmpersand;
            break;
        case XmlLess:
            escaped = XmlEscapedLess;
            break;
        case XmlGreater:
            escaped = XmlEscapedGreater;
            break;
        case XmlCarriageReturn:
            escaped = XmlEscapedCarriageReturn;
            break;
        case XmlDoubleQuote:
            escaped = attribute ? XmlEscapedQuote : StringView();
            break;
        case XmlTab:
            escaped = attribute ? XmlEscapedTab : StringView();
            break;
        case XmlLineFeed:
            escaped = attribute ? XmlEscapedLineFeed : StringView();
            break;
        default:
            break;
        }

        if (escaped.IsEmpty()) {
            continue;
        }

        out.Append(value.SliceBytes(start, index - start)).Append(escaped);
        start = index + 1;
    }

    out.Append(value.SliceBytes(start, value.ByteCount() - start));
    return Result<void>::Success();
}

// 열린 요소 하나다. scopeMark는 이 요소가 더한 네임스페이스 선언 전의 scopes_ 크기, tagAt은
// 시작 태그의 `<` 자리다.
struct XmlOpenElement {
    usize node = IndexNone;
    usize scopeMark = 0;
    usize lastChild = IndexNone;
    usize tagAt = 0;
};

// 네임스페이스 선언 하나다(prefix는 원문 안, 기본 네임스페이스는 빈 값).
struct XmlBinding {
    StringView prefix;
    XmlSpan uri;
};

// 시작 태그를 읽는 동안의 속성 하나다(이름은 원문 안).
struct XmlRawAttribute {
    StringView name;
    XmlSpan value;
    usize offset = 0;
};

// 문서 한 번의 읽기다.
class XmlParser {
public:
    XmlParser(StringView text, XmlDocument& out, XmlError& error) noexcept
        : text_(text), out_(out), error_(error), lineStarts_(out.storage.GetAllocator()),
          open_(out.storage.GetAllocator()), scopes_(out.storage.GetAllocator()),
          raw_(out.storage.GetAllocator()) {
    }

    Result<bool> Run() noexcept {
        auto checked = CheckCharacters();
        if (!checked || !checked.Value()) {
            return checked;
        }

        xmlUri_.offset = out_.storage.Size();
        xmlUri_.length = XmlNamespaceUri.ByteCount();
        if (auto stored = Store(XmlNamespaceUri); !stored) {
            return Result<bool>::Failure(stored.Error());
        }

        if (At(XmlPiOpen) && IsDeclarationAt(pos_)) {
            auto declared = ReadDeclaration();
            if (!declared || !declared.Value()) {
                return declared;
            }
        }

        auto before = ReadMisc(false);
        if (!before || !before.Value()) {
            return before;
        }

        if (pos_ >= text_.ByteCount()) {
            return Fail(pos_, "the document has no root element");
        }

        auto content = ReadContent();
        if (!content || !content.Value()) {
            return content;
        }

        return ReadMisc(true);
    }

private:
    Result<bool> Fail(usize offset, StringView message) noexcept {
        Locate(offset, error_.line, error_.column);
        if (auto assigned = error_.message.TryAssign(message); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    // format의 `{}`를 차례로 names(XmlEcho로 자른 것 — 자르면 `...`)로 채운 오류다.
    Result<bool> FailFormatted(usize offset, StringView format,
                               Span<const StringView> names) noexcept {
        StringBuilder<XmlMessageBytes> message(out_.storage.GetAllocator());
        usize next = 0;
        usize start = 0;
        for (usize at = 0; at + XmlFormatSlot.ByteCount() <= format.ByteCount(); ++at) {
            if (next >= names.Size() ||
                format.SliceBytes(at, XmlFormatSlot.ByteCount()) != XmlFormatSlot) {
                continue;
            }

            bool cut = false;
            message.Append(format.SliceBytes(start, at - start)).Append(XmlEcho(names[next], cut));
            if (cut) {
                message.Append(XmlEchoCut);
            }

            ++next;
            at += XmlFormatSlot.ByteCount() - 1;
            start = at + 1;
        }

        message.Append(format.SliceBytes(start, format.ByteCount() - start));
        if (auto built = message.Status(); !built) {
            return Result<bool>::Failure(built.Error());
        }

        return Fail(offset, message.View());
    }

    Result<bool> FailNamed(usize offset, StringView format, StringView name) noexcept {
        const StringView names[] = {name};
        return FailFormatted(offset, format, Span<const StringView>(names));
    }

    Result<bool> FailNamed(usize offset, StringView format, StringView first,
                           StringView second) noexcept {
        const StringView names[] = {first, second};
        return FailFormatted(offset, format, Span<const StringView>(names));
    }

    // offset의 행·열이다(줄 시작 표에서 이진 탐색).
    void Locate(usize offset, uint32& line, uint32& column) const noexcept {
        usize low = 0;
        usize high = lineStarts_.Size();
        while (high - low > 1) {
            const usize middle = low + (high - low) / 2;
            if (lineStarts_[middle] <= offset) {
                low = middle;
            } else {
                high = middle;
            }
        }

        line = uint32(low) + XmlFirstLine;
        column = uint32(offset - lineStarts_[low]) + XmlFirstColumn;
    }

    // UTF-8·`Char`를 보고 줄 시작 표를 만든다.
    Result<bool> CheckCharacters() noexcept {
        if (auto pushed = lineStarts_.TryPushBack(0); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        const usize size = text_.ByteCount();
        const char* data = text_.Data();
        for (usize at = 0; at < size; ++at) {
            if (data[at] == XmlLineFeed || (data[at] == XmlCarriageReturn &&
                                            (at + 1 >= size || data[at + 1] != XmlLineFeed))) {
                if (auto pushed = lineStarts_.TryPushBack(at + 1); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }
            }
        }

        if (const usize invalid = text_.FindInvalidUtf8(); invalid != IndexNone) {
            return Fail(invalid, "the text is not UTF-8");
        }

        auto points = text_.TryCodePoints();
        if (!points) {
            return Result<bool>::Failure(points.Error());
        }

        for (auto it = points.Value().begin(); it != points.Value().end(); ++it) {
            if (!XmlIsChar(*it)) {
                return Fail(usize(it.Position() - data),
                            "the text has a character that XML does not allow");
            }
        }

        return Result<bool>::Success(true);
    }

    // start부터 token을 찾는다(start가 끝이면 없음).
    usize FindFrom(StringView token, usize start) const noexcept {
        if (start >= text_.ByteCount()) {
            return StringView::NotFound;
        }

        const usize found = text_.SliceBytes(start, text_.ByteCount() - start)
                                .Find(token, StringComparison::CaseSensitive);
        return found == StringView::NotFound ? StringView::NotFound : start + found;
    }

    bool At(StringView token) const noexcept {
        return text_.SliceBytes(pos_, text_.ByteCount() - pos_)
            .StartsWith(token, StringComparison::CaseSensitive);
    }

    // at이 XML 선언(`<?xml` 뒤 공백이나 `?>`, 소문자만)인지다.
    bool IsDeclarationAt(usize at) const noexcept {
        const usize nameAt = at + XmlPiOpen.ByteCount();
        const usize after = nameAt + XmlDeclarationName.ByteCount();
        return after <= text_.ByteCount() &&
               text_.SliceBytes(nameAt, XmlDeclarationName.ByteCount()) == XmlDeclarationName &&
               (after == text_.ByteCount() || XmlIsSpace(text_.Data()[after]) ||
                text_.SliceBytes(after, text_.ByteCount() - after)
                    .StartsWith(XmlPiClose, StringComparison::CaseSensitive));
    }

    bool SkipSpaces() noexcept {
        const usize start = pos_;
        while (pos_ < text_.ByteCount() && XmlIsSpace(text_.Data()[pos_])) {
            ++pos_;
        }

        return pos_ != start;
    }

    // 이름 하나를 읽는다(없으면 빈 값 — pos_는 그대로).
    StringView ReadName() noexcept {
        const usize start = pos_;
        if (pos_ >= text_.ByteCount() || !XmlIsNameStart(text_.Data()[pos_])) {
            return StringView();
        }

        while (pos_ < text_.ByteCount() && XmlIsNameChar(text_.Data()[pos_])) {
            ++pos_;
        }

        return text_.SliceBytes(start, pos_ - start);
    }

    Result<void> Store(StringView bytes) noexcept {
        return out_.storage.TryAppend(Span<const char>(bytes.Data(), bytes.ByteCount()));
    }

    // chunk를 storage에 붙인다: CRLF·CR은 LF, attribute면 탭·LF(·줄 끝)는 공백이다.
    Result<void> StoreNormalized(StringView chunk, bool attribute) noexcept {
        usize start = 0;
        for (usize at = 0; at < chunk.ByteCount(); ++at) {
            const char c = chunk.Data()[at];
            const bool lineEnd = c == XmlCarriageReturn || c == XmlLineFeed;
            if (!lineEnd && !(attribute && c == XmlTab)) {
                continue;
            }

            if (c == XmlLineFeed && !attribute) {
                continue;
            }

            if (auto stored = Store(chunk.SliceBytes(start, at - start)); !stored) {
                return stored;
            }

            if (auto pushed = out_.storage.TryPushBack(attribute ? XmlSpace : XmlLineFeed);
                !pushed) {
                return pushed;
            }

            if (c == XmlCarriageReturn && at + 1 < chunk.ByteCount() &&
                chunk.Data()[at + 1] == XmlLineFeed) {
                ++at;
            }

            start = at + 1;
        }

        return Store(chunk.SliceBytes(start, chunk.ByteCount() - start));
    }

    // 참조(`&` 자리)를 풀어 storage에 붙인다. `&` 뒤는 이름이나 `#`·`#x` 숫자이고 바로 `;`다.
    Result<bool> ReadReference() noexcept {
        const usize start = pos_;
        const usize size = text_.ByteCount();
        const char* data = text_.Data();
        usize at = start + 1;
        if (at < size && data[at] == XmlHash) {
            ++at;
            uint32 base = XmlDecimalBase;
            if (at < size && data[at] == XmlHexMark) {
                base = XmlHexBase;
                ++at;
            }

            const usize digits = at;
            while (at < size && XmlDigitValue(data[at], base) < base) {
                ++at;
            }

            if (at >= size || data[at] != XmlSemicolon) {
                return Fail(start, "the '&' does not start a reference (write &amp;)");
            }

            pos_ = at + 1;
            const StringView whole = text_.SliceBytes(start, pos_ - start);
            char32_t point = 0;
            bool fits = at > digits;
            for (usize digit = digits; fits && digit < at; ++digit) {
                const uint32 value = XmlDigitValue(data[digit], base);
                fits = point <= (XmlLastPoint - value) / base;
                point = fits ? point * base + value : point;
            }

            if (!fits || !XmlIsChar(point)) {
                return FailNamed(start, "the reference '{}' is not a character XML allows", whole);
            }

            StringBuilder<XmlCodePointBytes> encoded(out_.storage.GetAllocator());
            if (auto appended = encoded.TryAppendCodePoint(uint32(point)); !appended) {
                return Result<bool>::Failure(appended.Error());
            }

            if (auto stored = Store(encoded.View()); !stored) {
                return Result<bool>::Failure(stored.Error());
            }

            return Result<bool>::Success(true);
        }

        pos_ = at;
        const StringView name = ReadName();
        if (name.IsEmpty() || pos_ >= size || data[pos_] != XmlSemicolon) {
            return Fail(start, "the '&' does not start a reference (write &amp;)");
        }

        ++pos_;
        for (const XmlEntity& entity : XmlEntities) {
            if (name == entity.name) {
                if (auto pushed = out_.storage.TryPushBack(entity.value); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }

                return Result<bool>::Success(true);
            }
        }

        return FailNamed(start, "the reference '{}' is not supported",
                         text_.SliceBytes(start, pos_ - start));
    }

    // `<?xml …?>` 선언이다(맨 앞에만).
    Result<bool> ReadDeclaration() noexcept {
        const usize start = pos_;
        pos_ += XmlPiOpen.ByteCount() + XmlDeclarationName.ByteCount();
        const StringView order[XmlDeclarationSlots] = {XmlVersionName, XmlEncodingName,
                                                       XmlStandaloneName};
        usize next = XmlVersionSlot;
        for (;;) {
            const bool spaced = SkipSpaces();
            if (At(XmlPiClose)) {
                pos_ += XmlPiClose.ByteCount();
                break;
            }

            if (pos_ >= text_.ByteCount()) {
                return Fail(start, "the XML declaration is not closed");
            }

            const usize nameAt = pos_;
            const StringView name = ReadName();
            if (!spaced || name.IsEmpty()) {
                return Fail(nameAt, "the XML declaration has unexpected text");
            }

            usize slot = next;
            while (slot < XmlDeclarationSlots && name != order[slot]) {
                ++slot;
            }

            if (slot == XmlDeclarationSlots || (next == XmlVersionSlot && slot != XmlVersionSlot)) {
                return FailNamed(nameAt, "the XML declaration has an unexpected '{}'", name);
            }

            next = slot + 1;
            StringView value;
            auto read = ReadDeclarationValue(value);
            if (!read || !read.Value()) {
                return read;
            }

            if (slot == XmlVersionSlot && value != XmlVersionValue) {
                return FailNamed(nameAt, "the XML declaration has the version '{}', not 1.0",
                                 value);
            }

            if (slot == XmlEncodingSlot && !EqualsIgnoringAsciiCase(value, XmlEncodingValue)) {
                return FailNamed(nameAt,
                                 "the XML declaration has the encoding '{}'; the file must be "
                                 "UTF-8",
                                 value);
            }

            if (slot == XmlStandaloneSlot && value != XmlStandaloneYes &&
                value != XmlStandaloneNo) {
                return FailNamed(nameAt, "the XML declaration has the standalone '{}'", value);
            }
        }

        if (next == XmlVersionSlot) {
            return Fail(start, "the XML declaration needs a version");
        }

        return Result<bool>::Success(true);
    }

    // 선언의 `= "값"`이다(참조 없음).
    Result<bool> ReadDeclarationValue(StringView& value) noexcept {
        SkipSpaces();
        if (pos_ >= text_.ByteCount() || text_.Data()[pos_] != XmlEquals) {
            return Fail(pos_, "the XML declaration needs '=' after a name");
        }

        ++pos_;
        SkipSpaces();
        const char quote = pos_ < text_.ByteCount() ? text_.Data()[pos_] : XmlSpace;
        if (quote != XmlDoubleQuote && quote != XmlSingleQuote) {
            return Fail(pos_, "the XML declaration needs a quoted value");
        }

        const usize valueStart = pos_ + 1;
        const usize valueEnd = FindFrom(StringView(&quote, 1), valueStart);
        if (valueEnd == StringView::NotFound) {
            return Fail(pos_, "the XML declaration is not closed");
        }

        value = text_.SliceBytes(valueStart, valueEnd - valueStart);
        pos_ = valueEnd + 1;
        return Result<bool>::Success(true);
    }

    // 주석·처리 명령·공백·(afterRoot가 아니면) 루트 시작 전까지다. 루트 밖의 글자·요소는 오류다.
    Result<bool> ReadMisc(bool afterRoot) noexcept {
        for (;;) {
            SkipSpaces();
            if (pos_ >= text_.ByteCount()) {
                return Result<bool>::Success(true);
            }

            if (At(XmlCommentOpen)) {
                auto skipped = SkipComment();
                if (!skipped || !skipped.Value()) {
                    return skipped;
                }

                continue;
            }

            if (At(XmlPiOpen)) {
                auto skipped = SkipProcessingInstruction();
                if (!skipped || !skipped.Value()) {
                    return skipped;
                }

                continue;
            }

            if (At(XmlDoctypeOpen)) {
                return Fail(pos_, "a DOCTYPE is not supported");
            }

            if (At(XmlCdataOpen)) {
                return Fail(pos_, "the document has a CDATA section outside the root element");
            }

            if (At(XmlMarkupOpen)) {
                return Fail(pos_, "the markup '<!' is not supported here");
            }

            if (At(XmlEndTagOpen)) {
                return Fail(pos_, "the document has an end tag outside the root element");
            }

            if (text_.Data()[pos_] == XmlLess) {
                if (afterRoot) {
                    return Fail(pos_, "the document has more than one root element");
                }

                return Result<bool>::Success(true);
            }

            return Fail(pos_, "the document has text outside the root element");
        }
    }

    Result<bool> SkipComment() noexcept {
        const usize start = pos_;
        const usize bodyStart = pos_ + XmlCommentOpen.ByteCount();
        const usize dashes = FindFrom(XmlCommentDashes, bodyStart);
        if (dashes == StringView::NotFound) {
            return Fail(start, "the comment is not closed");
        }

        const usize close = FindFrom(XmlCommentClose, bodyStart);
        if (close != dashes) {
            return Fail(dashes, "a comment cannot contain '--'");
        }

        pos_ = close + XmlCommentClose.ByteCount();
        return Result<bool>::Success(true);
    }

    // 처리 명령이다. 이름은 `xml`(대소문자 무시)이 아니고 뒤가 공백이나 `?>`다.
    Result<bool> SkipProcessingInstruction() noexcept {
        const usize start = pos_;
        if (IsDeclarationAt(start)) {
            return Fail(start, "the XML declaration must be at the start of the document");
        }

        pos_ += XmlPiOpen.ByteCount();
        const usize nameAt = pos_;
        const StringView name = ReadName();
        if (name.IsEmpty()) {
            return Fail(nameAt, "a processing instruction needs a name");
        }

        if (EqualsIgnoringAsciiCase(name, XmlDeclarationName)) {
            return FailNamed(nameAt, "the processing instruction name '{}' is reserved", name);
        }

        if (!SkipSpaces() && !At(XmlPiClose)) {
            return Fail(pos_, "the processing instruction name needs a space after it");
        }

        const usize close = FindFrom(XmlPiClose, pos_);
        if (close == StringView::NotFound) {
            return Fail(start, "the processing instruction is not closed");
        }

        pos_ = close + XmlPiClose.ByteCount();
        return Result<bool>::Success(true);
    }

    // 지금 열린 요소의 다음 자식으로 노드를 잇는다.
    Result<usize> AddNode(const XmlNode& node) noexcept {
        const usize index = out_.nodes.Size();
        if (auto pushed = out_.nodes.TryPushBack(node); !pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        if (!open_.IsEmpty()) {
            XmlOpenElement& parent = open_[open_.Size() - 1];
            out_.nodes[index].parent = parent.node;
            if (parent.lastChild == IndexNone) {
                out_.nodes[parent.node].firstChild = index;
            } else {
                out_.nodes[parent.lastChild].nextSibling = index;
            }

            parent.lastChild = index;
        }

        return Result<usize>::Success(index);
    }

    // 글자 노드를 연다(이미 열려 있으면 그대로). at은 글자 첫 byte다.
    Result<void> BeginText(usize at) noexcept {
        if (textNode_ != IndexNone) {
            return Result<void>::Success();
        }

        XmlNode node;
        node.kind = XmlNodeKind::Text;
        node.value.offset = out_.storage.Size();
        Locate(at, node.line, node.column);
        auto added = AddNode(node);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        textNode_ = added.Value();
        return Result<void>::Success();
    }

    void EndText() noexcept {
        if (textNode_ != IndexNone) {
            XmlNode& node = out_.nodes[textNode_];
            node.value.length = out_.storage.Size() - node.value.offset;
            textNode_ = IndexNone;
        }
    }

    // 루트 요소부터 그것이 닫힐 때까지다.
    Result<bool> ReadContent() noexcept {
        auto root = ReadStartTag();
        if (!root || !root.Value()) {
            return root;
        }

        while (!open_.IsEmpty()) {
            if (pos_ >= text_.ByteCount()) {
                EndText();
                const XmlOpenElement& unclosed = open_[open_.Size() - 1];
                return FailNamed(unclosed.tagAt, "the element <{}> is not closed",
                                 out_.View(out_.nodes[unclosed.node].name));
            }

            auto step = ReadContentStep();
            if (!step || !step.Value()) {
                return step;
            }
        }

        EndText();
        return Result<bool>::Success(true);
    }

    Result<bool> ReadContentStep() noexcept {
        const char c = text_.Data()[pos_];
        if (c == XmlAmpersand) {
            if (auto begun = BeginText(pos_); !begun) {
                return Result<bool>::Failure(begun.Error());
            }

            return ReadReference();
        }

        if (c != XmlLess) {
            return ReadCharacters();
        }

        if (At(XmlCommentOpen)) {
            return SkipComment();
        }

        if (At(XmlCdataOpen)) {
            return ReadCdata();
        }

        if (At(XmlPiOpen)) {
            return SkipProcessingInstruction();
        }

        if (At(XmlDoctypeOpen)) {
            return Fail(pos_, "a DOCTYPE is not supported");
        }

        if (At(XmlMarkupOpen)) {
            return Fail(pos_, "the markup '<!' is not supported here");
        }

        EndText();
        if (At(XmlEndTagOpen)) {
            return ReadEndTag();
        }

        return ReadStartTag();
    }

    Result<bool> ReadCharacters() noexcept {
        const usize start = pos_;
        while (pos_ < text_.ByteCount() && text_.Data()[pos_] != XmlLess &&
               text_.Data()[pos_] != XmlAmpersand) {
            ++pos_;
        }

        const StringView chunk = text_.SliceBytes(start, pos_ - start);
        const usize close = chunk.Find(XmlCdataClose, StringComparison::CaseSensitive);
        if (close != StringView::NotFound) {
            return Fail(start + close, "']]>' cannot appear in text");
        }

        if (auto begun = BeginText(start); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        if (auto stored = StoreNormalized(chunk, false); !stored) {
            return Result<bool>::Failure(stored.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<bool> ReadCdata() noexcept {
        const usize start = pos_;
        const usize bodyStart = pos_ + XmlCdataOpen.ByteCount();
        const usize close = FindFrom(XmlCdataClose, bodyStart);
        if (close == StringView::NotFound) {
            return Fail(start, "the CDATA section is not closed");
        }

        if (auto begun = BeginText(bodyStart); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        if (auto stored = StoreNormalized(text_.SliceBytes(bodyStart, close - bodyStart), false);
            !stored) {
            return Result<bool>::Failure(stored.Error());
        }

        pos_ = close + XmlCdataClose.ByteCount();
        return Result<bool>::Success(true);
    }

    // 속성 값(따옴표 자리)을 읽어 storage에 붙인다.
    Result<bool> ReadAttributeValue(XmlSpan& value) noexcept {
        const usize quoteAt = pos_;
        const char quote = pos_ < text_.ByteCount() ? text_.Data()[pos_] : XmlSpace;
        if (quote != XmlDoubleQuote && quote != XmlSingleQuote) {
            return Fail(pos_, "the attribute value needs quotes");
        }

        ++pos_;
        value.offset = out_.storage.Size();
        usize start = pos_;
        for (;;) {
            if (pos_ >= text_.ByteCount()) {
                return Fail(quoteAt, "the attribute value is not closed");
            }

            const char c = text_.Data()[pos_];
            if (c != quote && c != XmlAmpersand && c != XmlLess) {
                ++pos_;
                continue;
            }

            if (c == XmlLess) {
                return Fail(pos_, "the attribute value has '<'");
            }

            if (auto stored = StoreNormalized(text_.SliceBytes(start, pos_ - start), true);
                !stored) {
                return Result<bool>::Failure(stored.Error());
            }

            if (c == quote) {
                ++pos_;
                break;
            }

            auto referenced = ReadReference();
            if (!referenced || !referenced.Value()) {
                return referenced;
            }

            start = pos_;
        }

        value.length = out_.storage.Size() - value.offset;
        return Result<bool>::Success(true);
    }

    // prefix의 네임스페이스다(없으면 거짓). 빈 prefix는 기본 네임스페이스(선언 없으면 빈 값).
    bool Resolve(StringView prefix, XmlSpan& uri) const noexcept {
        if (prefix == XmlDeclarationName) {
            uri = xmlUri_;
            return true;
        }

        for (usize index = scopes_.Size(); index > 0; --index) {
            if (scopes_[index - 1].prefix == prefix) {
                uri = scopes_[index - 1].uri;
                return true;
            }
        }

        uri = XmlSpan();
        return prefix.IsEmpty();
    }

    // name을 접두·지역 이름으로 나눈다(콜론이 둘 이상이거나 비는 쪽이 있으면 거짓).
    static bool SplitName(StringView name, StringView& prefix, StringView& local) noexcept {
        const usize colon = name.Find(StringView(&XmlColon, 1), StringComparison::CaseSensitive);
        if (colon == StringView::NotFound) {
            prefix = StringView();
            local = name;
            return true;
        }

        prefix = name.SliceBytes(0, colon);
        local = name.SliceBytes(colon + 1, name.ByteCount() - colon - 1);
        return !prefix.IsEmpty() && !local.IsEmpty() &&
               local.Find(StringView(&XmlColon, 1), StringComparison::CaseSensitive) ==
                   StringView::NotFound;
    }

    // 원문 안의 이름을 storage에 둔다(XmlSpan으로 가리키게).
    Result<XmlSpan> StoreName(StringView name) noexcept {
        XmlSpan span{out_.storage.Size(), name.ByteCount()};
        if (auto stored = Store(name); !stored) {
            return Result<XmlSpan>::Failure(stored.Error());
        }

        return Result<XmlSpan>::Success(span);
    }

    Result<bool> ReadStartTag() noexcept {
        const usize tagAt = pos_;
        if (open_.Size() >= MaxXmlDepth) {
            return Fail(tagAt, "the elements are nested too deeply");
        }

        pos_ += XmlTagOpenBytes;
        const StringView name = ReadName();
        if (name.IsEmpty()) {
            return Fail(pos_, "an element name is expected after '<'");
        }

        const usize scopeMark = scopes_.Size();
        raw_.Clear();
        usize attributeCount = 0;
        bool empty = false;
        for (;;) {
            const bool spaced = SkipSpaces();
            if (At(XmlEmptyClose)) {
                pos_ += XmlEmptyClose.ByteCount();
                empty = true;
                break;
            }

            if (pos_ < text_.ByteCount() && text_.Data()[pos_] == XmlGreater) {
                ++pos_;
                break;
            }

            if (pos_ >= text_.ByteCount()) {
                return FailNamed(tagAt, "the start tag <{}> is not closed", name);
            }

            const usize attributeAt = pos_;
            const StringView attribute = ReadName();
            if (attribute.IsEmpty()) {
                return Fail(pos_, "an attribute name or the end of the tag is expected");
            }

            if (!spaced) {
                return Fail(attributeAt, "a space is expected before the attribute");
            }

            if (++attributeCount > MaxXmlAttributes) {
                return Fail(attributeAt, "the element has too many attributes");
            }

            SkipSpaces();
            if (pos_ >= text_.ByteCount() || text_.Data()[pos_] != XmlEquals) {
                return FailNamed(pos_, "'=' is expected after the attribute {}", attribute);
            }

            ++pos_;
            SkipSpaces();
            XmlSpan value;
            auto read = ReadAttributeValue(value);
            if (!read || !read.Value()) {
                return read;
            }

            auto declared = Declare(attribute, value, attributeAt, scopeMark);
            if (!declared || !declared.Value()) {
                return declared;
            }
        }

        auto element = AddElement(name, tagAt, scopeMark, empty);
        if (!element || !element.Value()) {
            return element;
        }

        if (empty) {
            if (auto truncated = scopes_.TryResize(scopeMark); !truncated) {
                return Result<bool>::Failure(truncated.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // 네임스페이스 선언이면 scopes_에(Namespaces 1.0 3절의 예약 규칙), 아니면 raw_에 넣는다.
    Result<bool> Declare(StringView attribute, XmlSpan value, usize at, usize scopeMark) noexcept {
        const bool isDefault = attribute == XmlnsName;
        if (!isDefault && !attribute.StartsWith(XmlnsPrefix, StringComparison::CaseSensitive)) {
            if (auto pushed = raw_.TryPushBack(XmlRawAttribute{attribute, value, at}); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            return Result<bool>::Success(true);
        }

        const StringView uri = out_.View(value);
        const StringView prefix =
            isDefault ? StringView()
                      : attribute.SliceBytes(XmlnsPrefix.ByteCount(),
                                             attribute.ByteCount() - XmlnsPrefix.ByteCount());
        if (!isDefault && (prefix.IsEmpty() ||
                           prefix.Find(StringView(&XmlColon, 1), StringComparison::CaseSensitive) !=
                               StringView::NotFound)) {
            return FailNamed(at, "the name '{}' is not a namespace declaration", attribute);
        }

        if (prefix == XmlnsName) {
            return FailNamed(at, "the prefix '{}' cannot be declared", prefix);
        }

        if (prefix == XmlDeclarationName) {
            if (uri != XmlNamespaceUri) {
                return Fail(at, "the prefix 'xml' cannot be bound to another namespace");
            }

            return Result<bool>::Success(true);
        }

        if (uri == XmlNamespaceUri || uri == XmlnsNamespaceUri) {
            return FailNamed(at, "the namespace '{}' is reserved", uri);
        }

        if (!isDefault && uri.IsEmpty()) {
            return FailNamed(at, "the prefix '{}' cannot be undeclared", prefix);
        }

        for (usize index = scopeMark; index < scopes_.Size(); ++index) {
            if (scopes_[index].prefix == prefix) {
                return FailNamed(at, "the attribute {} appears twice", attribute);
            }
        }

        if (scopes_.Size() >= MaxXmlNamespaceBindings) {
            return Fail(at, "the elements declare too many namespaces");
        }

        if (auto pushed = scopes_.TryPushBack(XmlBinding{prefix, value}); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    // 이름을 풀어 요소와 속성을 문서에 넣고, 빈 요소가 아니면 연다.
    Result<bool> AddElement(StringView name, usize tagAt, usize scopeMark, bool empty) noexcept {
        StringView prefix;
        StringView local;
        if (!SplitName(name, prefix, local)) {
            return FailNamed(tagAt + XmlTagOpenBytes, "the name '{}' is not a namespace name",
                             name);
        }

        XmlNode node;
        node.kind = XmlNodeKind::Element;
        if (!Resolve(prefix, node.namespaceUri)) {
            return FailNamed(tagAt + XmlTagOpenBytes, "the prefix '{}' is not declared", prefix);
        }

        auto stored = StoreName(name);
        if (!stored) {
            return Result<bool>::Failure(stored.Error());
        }

        node.name = stored.Value();
        node.localName =
            XmlSpan{node.name.offset + (name.ByteCount() - local.ByteCount()), local.ByteCount()};
        node.firstAttribute = out_.attributes.Size();
        node.attributeCount = raw_.Size();
        Locate(tagAt, node.line, node.column);
        for (usize index = 0; index < raw_.Size(); ++index) {
            auto added = AddAttribute(raw_[index], node.firstAttribute);
            if (!added || !added.Value()) {
                return added;
            }
        }

        auto element = AddNode(node);
        if (!element) {
            return Result<bool>::Failure(element.Error());
        }

        if (!empty) {
            if (auto pushed =
                    open_.TryPushBack(XmlOpenElement{element.Value(), scopeMark, IndexNone, tagAt});
                !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // 속성 하나를 풀어 넣는다(같은 (URI, 지역 이름)이 이 요소에 이미 있으면 오류 — 요소의 속성은
    // MaxXmlAttributes까지다).
    Result<bool> AddAttribute(const XmlRawAttribute& raw, usize first) noexcept {
        StringView prefix;
        StringView local;
        if (!SplitName(raw.name, prefix, local)) {
            return FailNamed(raw.offset, "the name '{}' is not a namespace name", raw.name);
        }

        XmlAttribute attribute;
        if (!prefix.IsEmpty() && !Resolve(prefix, attribute.namespaceUri)) {
            return FailNamed(raw.offset, "the prefix '{}' is not declared", prefix);
        }

        for (usize index = first; index < out_.attributes.Size(); ++index) {
            const XmlAttribute& other = out_.attributes[index];
            if (out_.View(other.localName) == local &&
                out_.View(other.namespaceUri) == out_.View(attribute.namespaceUri)) {
                return FailNamed(raw.offset, "the attribute {} appears twice", raw.name);
            }
        }

        auto stored = StoreName(raw.name);
        if (!stored) {
            return Result<bool>::Failure(stored.Error());
        }

        attribute.name = stored.Value();
        attribute.localName = XmlSpan{
            attribute.name.offset + (raw.name.ByteCount() - local.ByteCount()), local.ByteCount()};
        attribute.value = raw.value;
        Locate(raw.offset, attribute.line, attribute.column);
        if (auto pushed = out_.attributes.TryPushBack(attribute); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<bool> ReadEndTag() noexcept {
        const usize tagAt = pos_;
        pos_ += XmlEndTagOpen.ByteCount();
        const StringView name = ReadName();
        SkipSpaces();
        if (name.IsEmpty() || pos_ >= text_.ByteCount() || text_.Data()[pos_] != XmlGreater) {
            return Fail(tagAt, "the end tag is not well formed");
        }

        ++pos_;
        const XmlOpenElement top = open_[open_.Size() - 1];
        const StringView openName = out_.View(out_.nodes[top.node].name);
        if (name != openName) {
            return FailNamed(tagAt, "the end tag </{}> does not match <{}>", name, openName);
        }

        if (auto truncated = scopes_.TryResize(top.scopeMark); !truncated) {
            return Result<bool>::Failure(truncated.Error());
        }

        if (auto popped = open_.TryPopBack(); !popped) {
            return Result<bool>::Failure(popped.Error());
        }

        return Result<bool>::Success(true);
    }

    StringView text_;
    XmlDocument& out_;
    XmlError& error_;
    // 줄마다 첫 byte 자리다(CRLF는 줄 끝 하나).
    Array<usize> lineStarts_;
    Array<XmlOpenElement> open_;
    Array<XmlBinding> scopes_;
    Array<XmlRawAttribute> raw_;
    XmlSpan xmlUri_;
    usize pos_ = 0;
    usize textNode_ = IndexNone;
};

} // namespace

XmlDocument::XmlDocument(Allocator& allocator) noexcept
    : nodes(allocator), attributes(allocator), storage(allocator) {
}

bool XmlDocument::IsElement(const XmlNode& node, StringView namespaceUri,
                            StringView localName) const noexcept {
    return node.kind == XmlNodeKind::Element && View(node.localName) == localName &&
           View(node.namespaceUri) == namespaceUri;
}

const XmlAttribute* XmlDocument::FindAttribute(const XmlNode& element, StringView namespaceUri,
                                               StringView localName) const noexcept {
    for (usize index = 0; index < element.attributeCount; ++index) {
        const XmlAttribute& attribute = attributes[element.firstAttribute + index];
        if (View(attribute.localName) == localName &&
            View(attribute.namespaceUri) == namespaceUri) {
            return &attribute;
        }
    }

    return nullptr;
}

Result<bool> TryParseXml(StringView text, XmlDocument& out, XmlError& error) noexcept {
    if (!out.nodes.IsEmpty() || !out.attributes.IsEmpty() || !out.storage.IsEmpty()) {
        platform::Fatal("TryParseXml needs an empty XmlDocument");
    }

    const StringView body =
        text.StartsWith(XmlBom, StringComparison::CaseSensitive)
            ? text.SliceBytes(XmlBom.ByteCount(), text.ByteCount() - XmlBom.ByteCount())
            : text;
    XmlParser parser(body, out, error);
    auto read = parser.Run();
    if (!read || !read.Value()) {
        out.nodes.Clear();
        out.attributes.Clear();
        out.storage.Clear();
    }

    return read;
}

Result<void> AppendXmlText(StringBuilderBase& out, StringView value) noexcept {
    return XmlAppendEscaped(out, value, false);
}

Result<void> AppendXmlAttribute(StringBuilderBase& out, StringView value) noexcept {
    return XmlAppendEscaped(out, value, true);
}

} // namespace rocks
