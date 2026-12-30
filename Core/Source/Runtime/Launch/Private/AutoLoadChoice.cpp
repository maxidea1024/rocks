#include "AutoLoadChoice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Projects/AutoLoadProject.h>
#include <Projects/ProjectDescriptor.h>

namespace rocks::launch::detail {

namespace {

inline constexpr LogCategory LogAutoLoad{"Launch"};

bool HasSkipArgument(Span<const StringView> arguments,
                     Span<const StringView> skipArguments) noexcept {
    for (const StringView argument : arguments) {
        for (const StringView skip : skipArguments) {
            // '='로 끝나는 것은 값이 붙는 옵션이라 접두로 견준다("--run=text-sync").
            const bool matches = skip.EndsWith("=", StringComparison::CaseSensitive)
                                     ? argument.StartsWith(skip, StringComparison::CaseSensitive)
                                     : argument == skip;
            if (matches) {
                return true;
            }
        }
    }

    return false;
}

AutoLoadChoice ChooseFromFile(StringView file, String& project) noexcept {
    auto exists = ReadAutoLoadProject(file, project);
    if (!exists) {
        Log::Warning(LogAutoLoad,
                     "The auto-load file '{File}' could not be read ({Error}); starting without a "
                     "project",
                     file, StringView(ErrorCodeName(exists.Error())));
        return AutoLoadChoice::UnreadableFile;
    }

    if (!exists.Value() || project.IsEmpty()) {
        return AutoLoadChoice::NoProject;
    }

    auto marked = HasAutoLoadInProgress(file);
    if (!marked) {
        // 지난 실패를 확인하지 못했다. 깨진 프로젝트로 다시 들어가지 않게 건너뛴다.
        Log::Warning(LogAutoLoad,
                     "The auto-load marker of '{File}' could not be checked ({Error}); starting "
                     "without a project",
                     file, StringView(ErrorCodeName(marked.Error())));
        return AutoLoadChoice::UnreadableFile;
    }

    if (marked.Value()) {
        Log::Warning(LogAutoLoad,
                     "There was a problem auto-loading '{Project}'; auto-load is skipped until the "
                     "editor starts",
                     project.View());
        return AutoLoadChoice::PreviousFailure;
    }

    ProjectDescriptor descriptor;
    if (auto read = descriptor.TryRead(project.View()); !read) {
        Log::Warning(LogAutoLoad,
                     "The project '{Project}' could not be auto-loaded: {Reason}; starting without "
                     "a project",
                     project.View(), descriptor.ErrorText());
        return AutoLoadChoice::UnreadableProject;
    }

    if (auto written = WriteAutoLoadInProgress(file); !written) {
        Log::Warning(LogAutoLoad,
                     "The auto-load marker of '{File}' could not be written ({Error}); a failed "
                     "start will not be detected",
                     file, StringView(ErrorCodeName(written.Error())));
    }

    return AutoLoadChoice::Load;
}

} // namespace

AutoLoadChoice ChooseAutoLoadProject(StringView file, Span<const StringView> arguments,
                                     Span<const StringView> skipArguments,
                                     String& project) noexcept {
    project.Clear();
    if (HasSkipArgument(arguments, skipArguments)) {
        return AutoLoadChoice::Skipped;
    }

    const AutoLoadChoice choice = ChooseFromFile(file, project);
    if (choice != AutoLoadChoice::Load) {
        project.Clear();
    }

    return choice;
}

} // namespace rocks::launch::detail
