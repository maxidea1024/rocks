#include "InspectorStructText.h"

namespace rocks::editor {

namespace {

// 글자 둘레·항목 구분·키 값 구분이다(UE "(X=1.000000,Y=2.000000,Z=3.000000)").
constexpr StringView StructTextOpen = "(";
constexpr StringView StructTextClose = ")";
constexpr StringView StructTextSeparator = ",";
constexpr StringView StructTextAssign = "=";

bool IsAsciiSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\r' || value == '\n' || value == '\v' ||
           value == '\f';
}

// 항목 하나("키=값")를 읽어 맞는 성분 자리에 값을 둔다.
InspectorStructTextIssue TakeItem(StringView item, Span<const InspectorTextComponent> components,
                                  Span<StringView> values, Span<bool> seen) noexcept {
    StringView key;
    StringView value;
    if (!item.Split(StructTextAssign, key, value, StringComparison::CaseSensitive)) {
        return InspectorStructTextIssue::Malformed;
    }

    key = key.TrimAscii();
    value = value.TrimAscii();
    if (key.IsEmpty() || value.IsEmpty()) {
        return InspectorStructTextIssue::Malformed;
    }

    for (usize index = 0; index < components.Size(); ++index) {
        const InspectorTextComponent& component = components[index];
        const bool named =
            EqualsIgnoringAsciiCase(key, component.name) ||
            (!component.alias.IsEmpty() && EqualsIgnoringAsciiCase(key, component.alias));
        if (!named) {
            continue;
        }

        if (seen[index]) {
            return InspectorStructTextIssue::DuplicateKey;
        }

        seen[index] = true;
        values[index] = value;
        return InspectorStructTextIssue::None;
    }

    return InspectorStructTextIssue::UnknownKey;
}

} // namespace

StringView InspectorStructTextIssueName(InspectorStructTextIssue issue) noexcept {
    switch (issue) {
    case InspectorStructTextIssue::None:
        return "None";
    case InspectorStructTextIssue::Malformed:
        return "Malformed";
    case InspectorStructTextIssue::UnknownKey:
        return "UnknownKey";
    case InspectorStructTextIssue::DuplicateKey:
        return "DuplicateKey";
    case InspectorStructTextIssue::MissingKey:
        return "MissingKey";
    }

    return "Unknown";
}

Result<void> FormatInspectorStructText(Span<const StringView> names, Span<const StringView> values,
                                       String& out) noexcept {
    if (names.IsEmpty() || names.Size() != values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto opened = out.TryAppend(StructTextOpen); !opened) {
        return opened;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (index != 0) {
            if (auto separated = out.TryAppend(StructTextSeparator); !separated) {
                return separated;
            }
        }

        if (auto named = out.TryAppend(names[index]); !named) {
            return named;
        }

        if (auto assigned = out.TryAppend(StructTextAssign); !assigned) {
            return assigned;
        }

        if (auto valued = out.TryAppend(values[index]); !valued) {
            return valued;
        }
    }

    return out.TryAppend(StructTextClose);
}

Result<InspectorStructTextIssue>
ParseInspectorStructText(StringView text, Span<const InspectorTextComponent> components,
                         Span<StringView> values) noexcept {
    using Issue = InspectorStructTextIssue;
    if (components.IsEmpty() || components.Size() != values.Size() ||
        components.Size() > InspectorMaxTextComponents) {
        return Result<Issue>::Failure(ErrorCode::InvalidArgument);
    }

    StringView body = text.TrimAscii();
    const usize bytes = body.ByteCount();
    if (bytes >= 2 && body.SliceBytes(0, 1) == StructTextOpen &&
        body.SliceBytes(bytes - 1, 1) == StructTextClose) {
        body = body.SliceBytes(1, bytes - 2).TrimAscii();
    }

    if (body.IsEmpty()) {
        return Result<Issue>::Success(Issue::Malformed);
    }

    bool seenStorage[InspectorMaxTextComponents] = {};
    const Span<bool> seen(seenStorage, components.Size());
    StringView probeLeft;
    StringView probeRight;
    const bool commas =
        body.Split(StructTextSeparator, probeLeft, probeRight, StringComparison::CaseSensitive);
    usize start = 0;
    const char* data = body.Data();
    const usize size = body.ByteCount();
    for (usize index = 0; index <= size; ++index) {
        const bool end = index == size;
        const bool split = !end && (commas ? data[index] == ',' : IsAsciiSpace(data[index]));
        if (!end && !split) {
            continue;
        }

        const StringView item = body.SliceBytes(start, index - start).TrimAscii();
        start = index + 1;
        // 공백 구분의 겹친 공백은 빈 항목이다 — 건너뛴다. 쉼표 구분의 빈 항목은 잘못이다.
        if (item.IsEmpty()) {
            if (commas) {
                return Result<Issue>::Success(Issue::Malformed);
            }

            continue;
        }

        if (const Issue issue = TakeItem(item, components, values, seen); issue != Issue::None) {
            return Result<Issue>::Success(issue);
        }
    }

    for (usize index = 0; index < components.Size(); ++index) {
        if (!seen[index]) {
            return Result<Issue>::Success(Issue::MissingKey);
        }
    }

    return Result<Issue>::Success(Issue::None);
}

} // namespace rocks::editor
