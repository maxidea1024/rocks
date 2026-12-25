#include "ConsoleChoices.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>

namespace rocks::detail {

namespace {

bool IsSameName(StringView name, StringView text) noexcept {
    return EqualsIgnoringAsciiCase(name, text);
}

// "HealthSet.health"는 "health"로, "/Game/Abilities/Dash"는 "Dash"로도 고른다.
bool IsSameLastPart(StringView name, StringView text) noexcept {
    for (const StringView separator : {StringView("."), StringView("/")}) {
        StringView before;
        StringView last;
        if (name.Split(separator, before, last, StringComparison::CaseSensitive,
                       StringSearchDirection::FromEnd) &&
            EqualsIgnoringAsciiCase(last, text)) {
            return true;
        }
    }

    return false;
}

bool IsPartOfName(StringView name, StringView text) noexcept {
    return name.Contains(text, StringComparison::IgnoreAsciiCase);
}

} // namespace

ConsoleChoices::ConsoleChoices(StringView kind, Allocator& allocator) noexcept
    : kind_(kind), allocator_(&allocator), choices_(allocator) {
}

void ConsoleChoices::Add(uint64 number, const Result<void>& written, StringView name) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (!written) {
        error_ = written.Error();
        return;
    }

    Choice choice{number, String(*allocator_)};
    if (auto copied = choice.name.TryAppend(name); !copied) {
        error_ = copied.Error();
        return;
    }

    if (auto added = choices_.TryPushBack(Move(choice)); !added) {
        error_ = added.Error();
    }
}

Optional<usize> ConsoleChoices::FindNumber(StringView text) const noexcept {
    const auto number = TryParseUInt64(text);
    // 번호가 없는 것은 0이다.
    if (!number || number.Value() == 0) {
        return {};
    }

    for (usize index = 0; index < choices_.Size(); ++index) {
        if (choices_[index].number == number.Value()) {
            return index;
        }
    }

    return {};
}

Optional<usize> ConsoleChoices::Choose(StringView text, StringBuilderBase& out) const noexcept {
    if (error_ != ErrorCode::None) {
        out.AppendFormat("can't look for the {} ({})\n", kind_, ErrorCodeName(error_));
        return {};
    }

    if (const Optional<usize> numbered = FindNumber(text); numbered.HasValue()) {
        return numbered;
    }

    const bool isNumber = TryParseUInt64(text).IsOk();
    static constexpr Match Matches[] = {&IsSameName, &IsSameLastPart, &IsPartOfName};
    for (const Match match : Matches) {
        if (isNumber && match == &IsPartOfName) {
            break;
        }

        usize count = 0;
        usize first = 0;
        for (usize index = 0; index < choices_.Size(); ++index) {
            if (match(choices_[index].name.View(), text)) {
                first = count == 0 ? index : first;
                ++count;
            }
        }

        if (count == 1) {
            return first;
        }

        if (count > 1) {
            ListMatches(text, match, out);
            return {};
        }
    }

    out.AppendFormat("there is no {} \"{}\"\n", kind_, text);
    return {};
}

void ConsoleChoices::ListMatches(StringView text, Match match,
                                 StringBuilderBase& out) const noexcept {
    out.AppendFormat("more than one {} matches \"{}\", so choose one of these:\n", kind_, text);
    for (const Choice& choice : choices_) {
        if (!match(choice.name.View(), text)) {
            continue;
        }

        out.Append("  ");
        if (choice.number != 0) {
            out.AppendFormat("{} ", choice.number);
        }

        out.Append(choice.name.View()).Append("\n");
    }
}

} // namespace rocks::detail
