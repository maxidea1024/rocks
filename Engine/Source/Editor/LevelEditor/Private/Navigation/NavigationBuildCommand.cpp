// build-navigation 명령(Docs/Design/Navigation 14.12절).
#include "NavigationBuildCommand.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "LevelNavigationBuild.h"
#include "NavigationBuildOptions.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>

namespace rocks::editor {

namespace {

constexpr int32 ExitSuccess = 0;
constexpr int32 ExitFailure = 1;
constexpr int32 ExitUsage = 2;

// 프로젝트가 가진 레벨의 경로다(경로 순). 엔진과 엔진 플러그인의 레벨은 뺀다. 저장하면 색인이
// 바뀌므로 경로를 먼저 베낀다.
Result<void> CollectProjectLevels(ShellCommandletContext& context, Array<String>& out) noexcept {
    const AssetIndex& index = context.assets.Service().Index();
    for (usize at = 0; at < index.Count(); ++at) {
        const AssetIndexEntry& entry = index.At(at);
        if (entry.type != GeneratedType<LevelAsset>::Id() || entry.derived ||
            context.assets.Layout().IsEngineOwned(entry.mount)) {
            continue;
        }

        String path(context.allocator);
        if (auto copied = path.TryAssign(entry.path.View()); !copied) {
            return copied;
        }

        if (auto added = out.TryPushBack(Move(path)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PrintOutcome(const ShellCommandletContext& context, StringView path,
                          LevelNavigationOutcome outcome) noexcept {
    StringView text;
    switch (outcome) {
    case LevelNavigationOutcome::Built:
        text = "built and saved";
        break;
    case LevelNavigationOutcome::Current:
        text = "up to date";
        break;
    case LevelNavigationOutcome::Outdated:
        text = "needs a rebuild";
        break;
    case LevelNavigationOutcome::Skipped:
        text = "has no navigation, skipped";
        break;
    case LevelNavigationOutcome::Failed:
        // 까닭을 이미 썼다.
        return Result<void>::Success();
    }

    return context.Print(CommandletStream::Output, "{}: {}: {}\n", NavigationBuildCommandName, path,
                         text);
}

} // namespace

Result<int32> RunNavigationBuildCommand(ShellCommandletContext& context,
                                        Span<const StringView> args) noexcept {
    using Code = Result<int32>;
    NavigationBuildOptions options(context.allocator);
    const auto wrong = options.Read(args);
    if (!wrong) {
        return Code::Failure(wrong.Error());
    }

    if (!wrong.Value().IsEmpty()) {
        auto printed =
            context.Print(CommandletStream::Error, "{}: unknown argument '{}'\n{}\n",
                          NavigationBuildCommandName, wrong.Value(), NavigationBuildOptions::Usage);
        return printed ? Code::Success(ExitUsage) : Code::Failure(printed.Error());
    }

    Array<String> found(context.allocator);
    if (options.levels.IsEmpty()) {
        if (auto collected = CollectProjectLevels(context, found); !collected) {
            return Code::Failure(collected.Error());
        }

        for (const String& path : found) {
            if (auto added = options.levels.TryPushBack(path.View()); !added) {
                return Code::Failure(added.Error());
            }
        }
    }

    LevelNavigationBuild build(context, NavigationBuildCommandName);
    uint32 done = 0;
    uint32 outdated = 0;
    uint32 skipped = 0;
    uint32 failed = 0;
    for (const StringView path : options.levels) {
        const auto outcome = options.isCheck ? build.Check(path) : build.Build(path);
        if (!outcome) {
            return Code::Failure(outcome.Error());
        }

        switch (outcome.Value()) {
        case LevelNavigationOutcome::Built:
        case LevelNavigationOutcome::Current:
            ++done;
            break;
        case LevelNavigationOutcome::Outdated:
            ++outdated;
            break;
        case LevelNavigationOutcome::Skipped:
            ++skipped;
            break;
        case LevelNavigationOutcome::Failed:
            ++failed;
            break;
        }

        if (auto printed = PrintOutcome(context, path, outcome.Value()); !printed) {
            return Code::Failure(printed.Error());
        }
    }

    auto printed =
        options.isCheck
            ? context.Print(CommandletStream::Output,
                            "{}: {} up to date, {} need a rebuild, {} skipped, {} failed\n",
                            NavigationBuildCommandName, done, outdated, skipped, failed)
            : context.Print(CommandletStream::Output, "{}: {} built, {} skipped, {} failed\n",
                            NavigationBuildCommandName, done, skipped, failed);
    if (!printed) {
        return Code::Failure(printed.Error());
    }

    return Code::Success(outdated != 0 || failed != 0 ? ExitFailure : ExitSuccess);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
