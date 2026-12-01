#include <UiFramework/Text/RichText/RichTextMarkup.h>

namespace rocks::ui {

namespace {

// 이스케이프 하나다(UE FUnescapeHelper — &quot; &lt; &gt; &amp;).
struct MarkupEntity {
    StringView name;
    StringView value;
};

constexpr MarkupEntity MarkupEntities[] = {
    {"&quot;", "\""}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}};

bool IsMarkupNameByte(char c, bool element) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '.' || (element && c == '-');
}

bool IsMarkupSpaceByte(char c) noexcept {
    return c == ' ' || c == '\t';
}

enum class MarkupTokenKind : uint8 {
    Text,
    Open,
    Close
};

struct MarkupRawAttribute {
    usize nameBegin = 0;
    usize nameLength = 0;
    usize valueBegin = 0;
    usize valueLength = 0;
};

struct MarkupToken {
    MarkupTokenKind kind = MarkupTokenKind::Text;
    usize begin = 0;
    usize end = 0;
    usize nameBegin = 0;
    usize nameLength = 0;
    usize firstAttribute = 0;
    usize attributeCount = 0;
    bool selfClosing = false;
    // 짝이 없어 글자로 되돌린 태그다.
    bool asText = false;
};

// 본문을 이스케이프를 풀어 붙인다.
Result<void> AppendMarkupUnescaped(String& out, StringView text) noexcept {
    usize i = 0;
    usize copied = 0;
    while (i < text.ByteCount()) {
        if (text.Data()[i] != '&') {
            ++i;
            continue;
        }

        const MarkupEntity* found = nullptr;
        for (const MarkupEntity& entity : MarkupEntities) {
            if (text.ByteCount() - i >= entity.name.ByteCount() &&
                text.SliceBytes(i, entity.name.ByteCount()) == entity.name) {
                found = &entity;
                break;
            }
        }

        if (!found) {
            ++i;
            continue;
        }

        auto appended = out.TryAppend(text.SliceBytes(copied, i - copied));
        if (appended) {
            appended = out.TryAppend(found->value);
        }

        if (!appended) {
            return appended;
        }

        i += found->name.ByteCount();
        copied = i;
    }

    return out.TryAppend(text.SliceBytes(copied, text.ByteCount() - copied));
}

// input[at]의 '<'에서 시작하는 태그를 읽는다. 태그가 아니면 거짓이다.
bool ReadTag(StringView input, usize at, MarkupToken& token, Array<MarkupRawAttribute>& attributes,
             bool& outOfMemory) noexcept {
    const char* bytes = input.Data();
    const usize size = input.ByteCount();
    usize i = at + 1;
    token = {};
    token.begin = at;
    if (i < size && bytes[i] == '/') {
        // </> 또는 </Name>.
        ++i;
        const usize name = i;
        while (i < size && IsMarkupNameByte(bytes[i], true)) {
            ++i;
        }

        if (i >= size || bytes[i] != '>') {
            return false;
        }

        token.kind = MarkupTokenKind::Close;
        token.nameBegin = name;
        token.nameLength = i - name;
        token.end = i + 1;
        return true;
    }

    const usize name = i;
    while (i < size && IsMarkupNameByte(bytes[i], true)) {
        ++i;
    }

    if (i == name) {
        return false;
    }

    token.kind = MarkupTokenKind::Open;
    token.nameBegin = name;
    token.nameLength = i - name;
    token.firstAttribute = attributes.Size();
    for (;;) {
        usize spaces = i;
        while (spaces < size && IsMarkupSpaceByte(bytes[spaces])) {
            ++spaces;
        }

        if (spaces < size && bytes[spaces] == '>') {
            token.end = spaces + 1;
            return true;
        }

        if (spaces + 1 < size && bytes[spaces] == '/' && bytes[spaces + 1] == '>') {
            token.selfClosing = true;
            token.end = spaces + 2;
            return true;
        }

        // 속성은 공백 뒤에만 온다.
        if (spaces == i) {
            return false;
        }

        i = spaces;
        const usize attributeName = i;
        while (i < size && IsMarkupNameByte(bytes[i], false)) {
            ++i;
        }

        if (i == attributeName || i + 1 >= size || bytes[i] != '=' || bytes[i + 1] != '"') {
            return false;
        }

        const usize attributeNameLength = i - attributeName;
        i += 2;
        const usize value = i;
        while (i < size && bytes[i] != '"') {
            ++i;
        }

        if (i >= size) {
            return false;
        }

        if (!attributes.TryPushBack({attributeName, attributeNameLength, value, i - value})) {
            outOfMemory = true;
            return false;
        }

        ++token.attributeCount;
        ++i;
    }
}

} // namespace

RichTextMarkup::RichTextMarkup(Allocator& allocator) noexcept
    : allocator_(allocator), plain_(allocator), strings_(allocator), tags_(allocator),
      attributes_(allocator) {
}

Result<void> RichTextMarkup::Parse(StringView markup) noexcept {
    if (!markup.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1차: 글자·태그 토큰으로 나누고 짝을 맞춘다(짝 없는 태그는 글자로 되돌린다).
    Array<MarkupToken> tokens(allocator_);
    Array<MarkupRawAttribute> rawAttributes(allocator_);
    Array<usize> open(allocator_);
    usize textStart = 0;
    usize i = 0;
    const auto flushText = [&](usize end) noexcept -> Result<void> {
        if (end > textStart) {
            MarkupToken text;
            text.begin = textStart;
            text.end = end;
            return tokens.TryPushBack(text);
        }

        return Result<void>::Success();
    };
    while (i < markup.ByteCount()) {
        if (markup.Data()[i] != '<') {
            ++i;
            continue;
        }

        MarkupToken tag;
        bool outOfMemory = false;
        if (!ReadTag(markup, i, tag, rawAttributes, outOfMemory)) {
            if (outOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            ++i;
            continue;
        }

        if (auto flushed = flushText(i); !flushed) {
            return flushed;
        }

        if (tag.kind == MarkupTokenKind::Close) {
            const StringView name = markup.SliceBytes(tag.nameBegin, tag.nameLength);
            if (open.IsEmpty()) {
                tag.asText = true;
            } else {
                const MarkupToken& top = tokens[open[open.Size() - 1]];
                if (!name.IsEmpty() && markup.SliceBytes(top.nameBegin, top.nameLength) != name) {
                    tag.asText = true;
                } else {
                    (void)open.TryRemoveAt(open.Size() - 1);
                }
            }
        }

        if (auto added = tokens.TryPushBack(tag); !added) {
            return added;
        }

        if (tag.kind == MarkupTokenKind::Open && !tag.selfClosing) {
            if (auto pushed = open.TryPushBack(tokens.Size() - 1); !pushed) {
                return pushed;
            }
        }

        i = tag.end;
        textStart = i;
    }

    if (auto flushed = flushText(markup.ByteCount()); !flushed) {
        return flushed;
    }

    for (const usize unclosed : open) {
        tokens[unclosed].asText = true;
    }

    // 2차: 원문과 태그 목록을 만든다.
    String plain(allocator_);
    String strings(allocator_);
    Array<Tag> tags(allocator_);
    Array<Attribute> attributes(allocator_);
    Array<usize> stack(allocator_);
    const auto store = [&](StringView text, bool unescape, usize& offset,
                           usize& length) noexcept -> Result<void> {
        offset = strings.View().ByteCount();
        auto stored = unescape ? AppendMarkupUnescaped(strings, text) : strings.TryAppend(text);
        length = strings.View().ByteCount() - offset;
        return stored;
    };
    for (const MarkupToken& token : tokens) {
        if (token.kind == MarkupTokenKind::Text || token.asText) {
            if (auto appended = AppendMarkupUnescaped(
                    plain, markup.SliceBytes(token.begin, token.end - token.begin));
                !appended) {
                return appended;
            }

            continue;
        }

        if (token.kind == MarkupTokenKind::Close) {
            tags[stack[stack.Size() - 1]].end = plain.View().ByteCount();
            (void)stack.TryRemoveAt(stack.Size() - 1);
            continue;
        }

        Tag tag;
        tag.begin = plain.View().ByteCount();
        tag.end = tag.begin;
        tag.parent = stack.IsEmpty() ? NoParent : stack[stack.Size() - 1];
        tag.selfClosing = token.selfClosing;
        tag.firstAttribute = attributes.Size();
        tag.attributeCount = token.attributeCount;
        if (auto stored = store(markup.SliceBytes(token.nameBegin, token.nameLength), false,
                                tag.nameOffset, tag.nameLength);
            !stored) {
            return stored;
        }

        for (usize a = 0; a < token.attributeCount; ++a) {
            const MarkupRawAttribute& raw = rawAttributes[token.firstAttribute + a];
            Attribute attribute;
            auto stored = store(markup.SliceBytes(raw.nameBegin, raw.nameLength), false,
                                attribute.nameOffset, attribute.nameLength);
            if (stored) {
                stored = store(markup.SliceBytes(raw.valueBegin, raw.valueLength), true,
                               attribute.valueOffset, attribute.valueLength);
            }

            if (stored) {
                stored = attributes.TryPushBack(attribute);
            }

            if (!stored) {
                return stored;
            }
        }

        if (auto added = tags.TryPushBack(tag); !added) {
            return added;
        }

        if (!token.selfClosing) {
            if (auto pushed = stack.TryPushBack(tags.Size() - 1); !pushed) {
                return pushed;
            }
        }
    }

    plain_ = Move(plain);
    strings_ = Move(strings);
    tags_ = Move(tags);
    attributes_ = Move(attributes);
    return Result<void>::Success();
}

StringView RichTextMarkup::Plain() const noexcept {
    return plain_.View();
}

Span<const RichTextMarkup::Tag> RichTextMarkup::Tags() const noexcept {
    return tags_.View();
}

StringView RichTextMarkup::Name(const Tag& tag) const noexcept {
    return strings_.View().SliceBytes(tag.nameOffset, tag.nameLength);
}

StringView RichTextMarkup::AttributeName(const Tag& tag, usize index) const noexcept {
    if (index >= tag.attributeCount) {
        return {};
    }

    const Attribute& attribute = attributes_[tag.firstAttribute + index];
    return strings_.View().SliceBytes(attribute.nameOffset, attribute.nameLength);
}

StringView RichTextMarkup::AttributeValue(const Tag& tag, usize index) const noexcept {
    if (index >= tag.attributeCount) {
        return {};
    }

    const Attribute& attribute = attributes_[tag.firstAttribute + index];
    return strings_.View().SliceBytes(attribute.valueOffset, attribute.valueLength);
}

Optional<StringView> RichTextMarkup::FindAttribute(const Tag& tag, StringView name) const noexcept {
    for (usize i = 0; i < tag.attributeCount; ++i) {
        if (AttributeName(tag, i) == name) {
            return AttributeValue(tag, i);
        }
    }

    return {};
}

} // namespace rocks::ui
