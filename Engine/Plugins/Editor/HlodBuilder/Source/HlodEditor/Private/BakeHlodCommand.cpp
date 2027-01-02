#include "BakeHlodCommand.h"

#include "BakeHlodInputs.h"
#include "BakeHlodOptions.h"
#include "BakeHlodRun.h"

#include <Core/Commandlet/Commandlet.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>

namespace rocks {

Result<int32> RunBakeHlodCommand(const BakeHlodInputs& inputs,
                                 editor::ShellCommandletContext& context,
                                 Span<const StringView> args) noexcept {
    // 프로젝트를 여는 동안 온 요청이다.
    if (context.IsStopRequested()) {
        return Result<int32>::Success(CommandletCancelledExitCode);
    }

    if (args.Size() == 1 && args[0] == "--help") {
        auto printed =
            context.Print(CommandletStream::Output, "{}", StringView(BakeHlodOptions::Usage));
        return printed ? Result<int32>::Success(0) : Result<int32>::Failure(printed.Error());
    }

    BakeHlodOptions options;
    StringView problem;
    if (!ReadBakeHlodOptions(args, options, problem)) {
        auto printed = context.Print(CommandletStream::Error, "{}: {}\n{}", BakeHlodCommandName,
                                     problem, StringView(BakeHlodOptions::Usage));
        return printed ? Result<int32>::Success(BakeHlodMisused)
                       : Result<int32>::Failure(printed.Error());
    }

    BakeHlodRun run(inputs, context, options);
    return run.Run();
}

} // namespace rocks
