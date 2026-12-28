#include "CodeFormatMatch.h"

#include <Localization/TextMemory.h>
#include <Localization/TextPattern.h>

namespace rocks {

namespace {

// problem에 `<label> '<name>'`을 더한다. 같은 label이 이어지면 이름만 더한다.
void AppendFormatProblem(StringBuilderBase& problem, StringView label, StringView name,
                         StringView& lastLabel) noexcept {
    if (!problem.View().IsEmpty()) {
        problem.Append(", ");
    }

    if (label != lastLabel) {
        problem.Append(label).Append(" ");
        lastLabel = label;
    }

    problem.Append("'").Append(name).Append("'");
}

bool ContainsFormatName(Span<const StringView> names, StringView name) noexcept {
    for (const StringView candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

} // namespace

CodeFormatFile::CodeFormatFile() noexcept : path(TextAllocator()) {
}

ResolvedFormatCall::ResolvedFormatCall() noexcept
    : patterns(TextAllocator()), arguments(TextAllocator()) {
}

CodeFormatMatcher::Found CodeFormatMatcher::Find(const CodeFormatFile& file, StringView context,
                                                 StringView written, bool isText,
                                                 bool isArray) const noexcept {
    // 한 자리의 후보다. 둘 이상이면 어느 것인지 모른다.
    struct Candidates {
        const CodeFormatConstant* first = nullptr;
        usize count = 0;

        void Add(const CodeFormatConstant& constant) noexcept {
            first = first ? first : &constant;
            ++count;
        }

        Found Only() const noexcept {
            return count == 1 ? Found{first, false} : Found{nullptr, count != 0};
        }
    };

    Candidates members;
    Candidates inModule;
    Candidates anywhere;
    const bool isQualified = written.Contains("::", StringComparison::CaseSensitive);
    bool isOtherMember = false;
    for (const CodeFormatFile& candidate : files_) {
        const bool sameModule = candidate.root == file.root && candidate.domain == file.domain;
        for (const CodeFormatConstant& constant : candidate.scan.constants) {
            if (constant.isText != isText || constant.isArray != isArray ||
                !CodeFormatNameEndsWith(constant.name.View(), written)) {
                continue;
            }

            if (constant.inClass && !isQualified) {
                if (CodeFormatIsMemberVisible(constant.name.View(), context)) {
                    members.Add(constant);
                } else {
                    isOtherMember = true;
                }

                continue;
            }

            anywhere.Add(constant);
            if (sameModule) {
                inModule.Add(constant);
            }
        }
    }

    if (members.count != 0) {
        return members.Only();
    }

    if (isOtherMember && !context.IsEmpty()) {
        // 상속한 상수일 수 있다(기반 클래스는 읽지 않는다).
        return Found{nullptr, true};
    }

    return inModule.count != 0 ? inModule.Only() : anywhere.Only();
}

Result<void> CodeFormatMatcher::AddPattern(const CodeFormatFile& file, const CodeFormatCall& call,
                                           const CodeFormatPattern& pattern,
                                           ResolvedFormatCall& out) const noexcept {
    const auto addGap = [&out](CodeFormatGap gap) noexcept {
        out.gap = out.gap == CodeFormatGap::None ? gap : out.gap;
    };
    if (pattern.name.IsEmpty()) {
        return out.patterns.TryPushBack(&pattern);
    }

    const Found found =
        Find(file, call.classContext.View(), pattern.name.View(), true, pattern.isElement);
    out.isTextCall = out.isTextCall || found.constant || found.isAmbiguous;
    if (!found.constant) {
        addGap(CodeFormatGap::UnknownName);
        return Result<void>::Success();
    }

    addGap(found.constant->gap);
    bool isFound = false;
    for (const CodeFormatPattern& inner : found.constant->patterns) {
        if (pattern.element != IndexNone && inner.position != pattern.element) {
            continue;
        }

        isFound = true;
        // 다른 상수를 가리키는 상수는 더 따라가지 않는다.
        if (!inner.name.IsEmpty()) {
            addGap(CodeFormatGap::UnknownName);
            continue;
        }

        if (auto pushed = out.patterns.TryPushBack(&inner); !pushed) {
            return pushed;
        }
    }

    if (!isFound) {
        addGap(CodeFormatGap::Expression);
    }

    return Result<void>::Success();
}

Result<void> CodeFormatMatcher::Resolve(const CodeFormatFile& file, const CodeFormatCall& call,
                                        ResolvedFormatCall& out) const noexcept {
    out.patterns.Clear();
    out.arguments.Clear();
    out.gap = call.gap;
    out.isTextCall = !call.isUncertain;
    for (const CodeFormatPattern& pattern : call.patterns) {
        if (auto added = AddPattern(file, call, pattern, out); !added) {
            return added;
        }
    }

    // 넘긴 이름을 다 알지 못하면 어느 후보와도 견줄 수 없다.
    if (!call.argumentsRead) {
        out.patterns.Clear();
        return Result<void>::Success();
    }

    for (const CodeFormatArgument& argument : call.arguments) {
        StringView name = argument.text.View();
        if (argument.isConstant) {
            const Found found = Find(file, call.classContext.View(), name, false, false);
            if (!found.constant) {
                out.patterns.Clear();
                out.arguments.Clear();
                out.gap = CodeFormatGap::UnknownName;
                return Result<void>::Success();
            }

            name = found.constant->value.View();
        }

        if (auto pushed = out.arguments.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> CompareFormatArguments(StringView source, Span<const StringView> arguments,
                                    StringBuilderBase& problem) noexcept {
    problem.Clear();
    detail::TextPatternArgumentSet wanted;
    if (CheckTextPattern(source, wanted).Failed()) {
        return Result<bool>::Success(false);
    }

    StringView label;
    for (uint32 index = 0; index < wanted.count; ++index) {
        if (!ContainsFormatName(arguments, wanted.Name(index))) {
            AppendFormatProblem(problem, "missing", wanted.Name(index), label);
        }
    }

    for (usize index = 0; index < arguments.Size(); ++index) {
        const StringView name = arguments[index];
        if (ContainsFormatName(Span<const StringView>(arguments.Data(), index), name)) {
            AppendFormatProblem(problem, "repeated", name, label);
            continue;
        }

        bool isUsed = false;
        for (uint32 at = 0; at < wanted.count && !isUsed; ++at) {
            isUsed = wanted.Name(at) == name;
        }

        if (!isUsed) {
            AppendFormatProblem(problem, "unused", name, label);
        }
    }

    if (auto built = problem.Status(); !built) {
        return Result<bool>::Failure(built.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
