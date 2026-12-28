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

const CodeFormatConstant* CodeFormatMatcher::Find(const CodeFormatFile& file, StringView written,
                                                  bool isText, bool isArray) const noexcept {
    const CodeFormatConstant* anywhere = nullptr;
    const CodeFormatConstant* inModule = nullptr;
    usize anywhereCount = 0;
    usize moduleCount = 0;
    for (const CodeFormatFile& candidate : files_) {
        const bool sameModule = candidate.root == file.root && candidate.domain == file.domain;
        for (const CodeFormatConstant& constant : candidate.scan.constants) {
            if (constant.value.IsEmpty() != isText || (isText && constant.isArray != isArray) ||
                !CodeFormatNameEndsWith(constant.name.View(), written)) {
                continue;
            }

            anywhere = &constant;
            ++anywhereCount;
            if (sameModule) {
                inModule = &constant;
                ++moduleCount;
            }
        }
    }

    if (moduleCount != 0) {
        return moduleCount == 1 ? inModule : nullptr;
    }

    return anywhereCount == 1 ? anywhere : nullptr;
}

Result<void> CodeFormatMatcher::Resolve(const CodeFormatFile& file, const CodeFormatCall& call,
                                        ResolvedFormatCall& out) const noexcept {
    out.patterns.Clear();
    out.arguments.Clear();
    out.gap = call.gap;
    if (call.gap == CodeFormatGap::Arguments || call.gap == CodeFormatGap::Unbalanced) {
        return Result<void>::Success();
    }

    for (const CodeFormatArgument& argument : call.arguments) {
        StringView name = argument.text.View();
        if (argument.isConstant) {
            const CodeFormatConstant* constant = Find(file, name, false, false);
            if (!constant) {
                // 넘긴 이름을 다 알지 못하면 어느 후보와도 견줄 수 없다.
                out.arguments.Clear();
                out.gap = CodeFormatGap::UnknownName;
                return Result<void>::Success();
            }

            name = constant->value.View();
        }

        if (auto pushed = out.arguments.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    const auto addGap = [&out](CodeFormatGap gap) noexcept {
        out.gap = out.gap == CodeFormatGap::None ? gap : out.gap;
    };
    for (const CodeFormatPattern& pattern : call.patterns) {
        if (pattern.name.IsEmpty()) {
            if (auto pushed = out.patterns.TryPushBack(&pattern); !pushed) {
                return pushed;
            }

            continue;
        }

        const CodeFormatConstant* constant =
            Find(file, pattern.name.View(), true, pattern.isElement);
        if (!constant) {
            addGap(CodeFormatGap::UnknownName);
            continue;
        }

        addGap(constant->gap);
        for (const CodeFormatPattern& inner : constant->patterns) {
            // 다른 상수를 가리키는 상수는 더 따라가지 않는다.
            if (!inner.name.IsEmpty()) {
                addGap(CodeFormatGap::UnknownName);
                continue;
            }

            if (auto pushed = out.patterns.TryPushBack(&inner); !pushed) {
                return pushed;
            }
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
