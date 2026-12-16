#include "ShellTagSources.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Platform/File.h>
#include <Tags/TagDictionaryBuilder.h>

namespace rocks::editor {

namespace {

// config를 out에 한 번만 더한다(빈 이름은 건너뛴다).
Result<void> AddShellConfigDirectory(Allocator& allocator, StringView config,
                                     Array<String>& out) noexcept {
    if (config.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const String& known : out) {
        if (known.View() == config) {
            return Result<void>::Success();
        }
    }

    String copy(allocator);
    if (auto assigned = copy.TryAssign(config); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

Result<void> CollectShellConfigDirectories(Allocator& allocator, const ProjectLayout& layout,
                                           Array<String>& out) noexcept {
    if (!layout.EngineDirectory().IsEmpty()) {
        auto engineConfig = Path::Combine(allocator, layout.EngineDirectory(), "Config");
        if (!engineConfig) {
            return Result<void>::Failure(engineConfig.Error());
        }

        if (auto added = AddShellConfigDirectory(allocator, engineConfig.Value().View(), out);
            !added) {
            return added;
        }
    }

    return AddShellConfigDirectory(allocator, layout.ConfigDirectory(), out);
}

Result<void> AddShellTagSources(Allocator& allocator, tags::TagDictionaryBuilder& builder,
                                Span<const String> configs) noexcept {
    if (auto natives = builder.TryAddRegisteredNatives(); !natives) {
        return natives;
    }

    for (const String& config : configs) {
        auto directory = Path::Combine(allocator, config.View(), ShellTagSourceDirectoryName);
        if (!directory) {
            return Result<void>::Failure(directory.Error());
        }

        if (auto added =
                builder.TryAddDirectory(platform::PhysicalFileSystem(), directory.Value().View());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
