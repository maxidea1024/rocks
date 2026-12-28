#include "LevelScriptSources.h"

#include <Core/Error.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Platform/File.h>
#include <SparksTools/LevelScriptWorkspace.h>

namespace rocks::editor {

namespace level_script_sources_file {

namespace {

constexpr StringView ToolNameSeparator = ".";

constexpr TextLiteral NoProjectText =
    Loc("LevelEditor.LevelScript.NoProject", "No project is open.");

Result<void> ViewAll(const Array<String>& texts, Array<StringView>& out) noexcept {
    for (const String& text : texts) {
        if (auto added = out.TryPushBack(text.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace level_script_sources_file

using namespace level_script_sources_file;

bool HasLevelScriptServices(const LevelEditorMenuContext& context) noexcept {
    return context.levels != nullptr && context.types != nullptr && context.settings != nullptr &&
           context.assets != nullptr && context.sparks != nullptr &&
           context.sourceCode != nullptr && context.notifications != nullptr;
}

StringView LevelScriptTypeName(const TypeSchema& schema) noexcept {
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size());
}

bool IsSparksClassName(StringView toolName) noexcept {
    return toolName.Contains(ToolNameSeparator);
}

LevelScriptSources::LevelScriptSources(Allocator& allocator) noexcept
    : allocator_(allocator), packages_(allocator), schemas_(allocator), packageViews_(allocator),
      schemaViews_(allocator) {
}

Result<bool> LevelScriptSources::Load(const LevelEditorMenuContext& context, bool withSchemas,
                                      sparks::tools::LevelScriptWorkspace& scripts,
                                      Text& problem) noexcept {
    Clear();
    auto found = Find(context, withSchemas, scripts, problem);
    if (!found || !found.Value()) {
        Clear();
    }

    return found;
}

Result<bool> LevelScriptSources::Find(const LevelEditorMenuContext& context, bool withSchemas,
                                      sparks::tools::LevelScriptWorkspace& scripts,
                                      Text& problem) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    String reason(allocator_);
    auto found = context.sparks->FindPackageFolders(files, packages_, reason);
    if (!found && found.Error() == ErrorCode::NotReady) {
        problem = Text(NoProjectText);
        return Result<bool>::Success(false);
    }

    if (found && found.Value() && withSchemas) {
        found = context.sparks->FindSchemaFolders(files, schemas_, reason);
    }

    if (found && found.Value()) {
        auto viewed = ViewAll(packages_, packageViews_);
        if (viewed) {
            viewed = ViewAll(schemas_, schemaViews_);
        }

        if (!viewed) {
            return Result<bool>::Failure(viewed.Error());
        }

        found = scripts.Load(files, packageViews_.View(), schemaViews_.View(), reason);
    }

    if (found && !found.Value()) {
        problem = Text::FromValue(reason.View());
    }

    return found;
}

void LevelScriptSources::Clear() noexcept {
    packageViews_.Clear();
    schemaViews_.Clear();
    packages_.Clear();
    schemas_.Clear();
}

} // namespace rocks::editor
