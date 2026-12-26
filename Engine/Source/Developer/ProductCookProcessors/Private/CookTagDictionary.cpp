#include "CookTagDictionary.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Projects/ProjectPluginSet.h>
#include <SparksDictionaryExport/SparksConfigSources.h>
#include <Tags/TagDictionary.h>

namespace rocks {
namespace {

inline constexpr LogCategory LogCookTags{"Cook.Tags"};

// 원본 오류 글의 inline byte 수다(넘으면 allocator로 자란다).
constexpr usize TagReportBytes = 1024;

Result<bool> TagsUnavailable(const ProjectLayout& layout, ErrorCode error,
                             StringView reason) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(error);
    }

    Log::Error(LogCookTags,
               "The tag dictionary of {Root} could not be built ({Error}), so ability effects "
               "cannot be cooked: {Reason}",
               layout.Root(), ErrorCodeName(error), reason);
    return Result<bool>::Success(false);
}

} // namespace

Result<bool> BuildCookTagDictionary(Allocator& allocator, const ProjectLayout& layout,
                                    tags::TagDictionary& out) noexcept {
    ProjectPluginSet plugins;
    if (auto resolved = ResolveToolPlugins(layout, plugins); !resolved) {
        return TagsUnavailable(layout, resolved.Error(), plugins.ErrorText());
    }

    Array<String> configs(allocator);
    if (auto collected = CollectSparksConfigDirectories(allocator, layout.EngineDirectory(),
                                                        layout.ConfigDirectory(), plugins, configs);
        !collected) {
        return TagsUnavailable(layout, collected.Error(), "the Config folders could not be listed");
    }

    StringBuilder<TagReportBytes> report(allocator);
    if (auto built = BuildSparksTagDictionary(allocator, configs.View(), out, report); !built) {
        return TagsUnavailable(layout, built.Error(), report.View());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
