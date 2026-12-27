#include <EditorBackend/ProjectBuild/SparksSchemaFolders.h>

#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <Platform/File.h>

namespace rocks::editor {
namespace {

constexpr usize SchemaPathBytes = 1024;
// 프로젝트의 리터럴 사전 폴더다(Rocks.Build SparksCompileRunner.DictionaryFolder).
constexpr StringView LiteralDictionaryPath = "Intermediate/Sparks";

// path가 폴더면 found에 더하고 true다. 없으면 false다.
Result<bool> AddSchemaFolder(platform::FileSystem& files, const StringBuilderBase& path,
                             Array<String>& found) noexcept {
    if (path.HasFailed()) {
        return Result<bool>::Failure(path.Status().Error());
    }

    bool exists = false;
    if (const auto asked =
            files.DirectoryExists(path.View().Data(), path.View().ByteCount(), exists);
        !asked) {
        return Result<bool>::Failure(FileErrorCode(asked));
    }

    if (!exists) {
        return Result<bool>::Success(false);
    }

    String folder(found.GetAllocator());
    if (auto assigned = folder.TryAssign(path.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    auto pushed = found.TryPushBack(Move(folder));
    return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
}

Result<bool> RefuseSchema(StringView path, StringView reason, String& problem) noexcept {
    StringBuilder<SchemaPathBytes> text(problem.GetAllocator());
    text.AppendFormat("{}: {}", path, reason);
    if (text.HasFailed()) {
        return Result<bool>::Failure(text.Status().Error());
    }

    auto assigned = problem.TryAssign(text.View());
    return assigned ? Result<bool>::Success(false) : Result<bool>::Failure(assigned.Error());
}

} // namespace

Result<bool> FindSparksSchemaFolders(platform::FileSystem& files,
                                     const SparksSchemaLocation& location, Array<String>& out,
                                     String& problem) noexcept {
    out.Clear();
    problem.Clear();
    Allocator& allocator = out.GetAllocator();
    StringBuilder<SchemaPathBytes> game(allocator);
    if (auto made = EditorTargetOutputFolder(location.projectDirectory, location.projectName,
                                             location.configuration, game);
        !made) {
        return Result<bool>::Failure(made.Error());
    }

    if (location.sdkRoot.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> found(allocator);
    StringBuilder<SchemaPathBytes> engine(allocator);
    engine.AppendFormat("{}/Configurations/{}/{}/Sparks/Schema", location.sdkRoot,
                        location.configuration, EditorTargetSuffix);
    auto added = AddSchemaFolder(files, engine, found);
    if (added && !added.Value()) {
        return RefuseSchema(engine.View(),
                            "the SDK has no Sparks schema folder; export the SDK again", problem);
    }

    if (added) {
        game.Append("/Metadata");
        added = AddSchemaFolder(files, game, found);
        if (added && !added.Value()) {
            return RefuseSchema(game.View(),
                                "the game modules have no Sparks schema folder; build the project "
                                "first",
                                problem);
        }
    }

    if (added) {
        StringBuilder<SchemaPathBytes> dictionary(allocator);
        dictionary.AppendFormat("{}/{}", location.projectDirectory, LiteralDictionaryPath);
        added = AddSchemaFolder(files, dictionary, found);
    }

    if (!added) {
        return added;
    }

    out = Move(found);
    return Result<bool>::Success(true);
}

} // namespace rocks::editor
