#include "RigNameText.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::rig_nodes {

namespace {

constexpr char ToLower(char letter) noexcept {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
}

// 다음 글자가 시작하는 자리다. UTF-8의 글자 하나는 여러 바이트일 수 있다.
usize NextCharacter(StringView text, usize at) noexcept {
    do {
        ++at;
    } while (at < text.ByteCount() && (static_cast<uint8>(text.Data()[at]) & 0xC0) == 0x80);
    return at;
}

} // namespace

StringView WithoutModuleName(StringView text) noexcept {
    usize start = text.ByteCount();
    while (start != 0 && text.Data()[start - 1] != ModuleSeparator) {
        --start;
    }

    return StringView(text.Data() + start, text.ByteCount() - start);
}

StringView ShortElementText(RigNodeContext& context, uint32 element) noexcept {
    // 메시의 본에는 '/'가 든 이름이 있을 수 있다. 모듈의 요소에만 앞이 붙어 있다.
    const StringView text = context.ElementText(element);
    return context.Hierarchy().ModuleOf(element) == RigHierarchy::NoModule
               ? text
               : WithoutModuleName(text);
}

void RigNameText::Append(StringView text) noexcept {
    const usize count = math::Min(text.ByteCount(), sizeof(bytes_) - size_);
    if (count != 0) {
        platform::MemoryCopy(bytes_ + size_, text.Data(), count);
        size_ += count;
    }
}

bool ReplaceNameText(StringView name, StringView old, StringView replacement, RigTextMatch match,
                     RigNameText& out) noexcept {
    const bool isFound = !old.IsEmpty() && (match == RigTextMatch::End     ? name.EndsWith(old)
                                            : match == RigTextMatch::Start ? name.StartsWith(old)
                                                                           : name.Contains(old));
    if (!isFound) {
        return false;
    }

    if (match == RigTextMatch::End) {
        out.Append(name.SliceBytes(0, name.ByteCount() - old.ByteCount()));
        out.Append(replacement);
        return true;
    }

    // 찾은 것마다 그 앞까지 옮기고 새 글을 넣는다. 넣은 글에서는 다시 찾지 않는다.
    StringView rest = name;
    bool isOpen = true;
    while (isOpen) {
        const usize found = rest.Find(old);
        const bool isUsed =
            found != StringView::NotFound && (match == RigTextMatch::Anywhere || found == 0);
        if (!isUsed) {
            break;
        }

        out.Append(rest.SliceBytes(0, found));
        out.Append(replacement);
        const usize next = found + old.ByteCount();
        rest = rest.SliceBytes(next, rest.ByteCount() - next);
        isOpen = match == RigTextMatch::Anywhere;
    }

    out.Append(rest);
    return true;
}

bool IsNameWildcard(StringView pattern) noexcept {
    return pattern.Contains("*") || pattern.Contains("?");
}

bool MatchesNamePattern(StringView text, StringView pattern) noexcept {
    if (!IsNameWildcard(pattern)) {
        return pattern.IsEmpty() || text.Contains(pattern);
    }

    // 마지막 *가 삼킨 끝을 한 글자씩 늘려 가며 다시 맞춘다. 앞의 *로는 돌아가지 않아도 된다.
    const usize textEnd = text.ByteCount();
    const usize patternEnd = pattern.ByteCount();
    usize at = 0;
    usize wanted = 0;
    usize afterStar = StringView::NotFound;
    usize swallowed = 0;
    while (at < textEnd) {
        const char next = wanted < patternEnd ? pattern.Data()[wanted] : '\0';
        if (wanted < patternEnd && next == '*') {
            afterStar = ++wanted;
            swallowed = at;
        } else if (wanted < patternEnd && next == '?') {
            at = NextCharacter(text, at);
            ++wanted;
        } else if (wanted < patternEnd && ToLower(next) == ToLower(text.Data()[at])) {
            ++at;
            ++wanted;
        } else if (afterStar != StringView::NotFound) {
            swallowed = NextCharacter(text, swallowed);
            at = swallowed;
            wanted = afterStar;
        } else {
            return false;
        }
    }

    while (wanted < patternEnd && pattern.Data()[wanted] == '*') {
        ++wanted;
    }

    return wanted == patternEnd;
}

} // namespace rocks::rig_nodes
