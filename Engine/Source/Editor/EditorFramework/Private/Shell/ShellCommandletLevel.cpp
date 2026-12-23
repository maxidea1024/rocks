// 명령이 쓸 레벨을 연다(Docs/Design/RocksStrata 53.3절).
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Error.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <LevelAssets/LevelAsset.generated.h>

namespace rocks::editor {

namespace {

// path의 색인 항목이다. 없으면 옮긴 자리를 별칭으로 찾는다. 그래도 없으면 null이다.
Result<const AssetIndexEntry*> FindCommandletAsset(AssetService& service,
                                                   const LogicalPath& path) noexcept {
    using Found = Result<const AssetIndexEntry*>;
    auto found = service.Index().FindByPath(path);
    if (found) {
        return found;
    }

    if (found.Error() != ErrorCode::NotFound) {
        return Found::Failure(found.Error());
    }

    auto aliases = service.Aliases(path.GetMount());
    if (!aliases) {
        return Found::Failure(aliases.Error());
    }

    const usize at = aliases.Value()->Find(path.Key());
    if (at == AssetAliasNone) {
        return Found::Success(nullptr);
    }

    auto moved = service.Index().FindById(aliases.Value()->At(at).asset);
    return moved ? Found::Success(moved.Value()) : Found::Success(nullptr);
}

// 까닭 한 줄을 쓰고 거짓을 돌려준다.
template <typename... Args>
Result<bool> RefuseLevel(ShellCommandletContext& context, StringView format,
                         const Args&... args) noexcept {
    auto printed = context.Print(CommandletStream::Error, format, args...);
    return printed ? Result<bool>::Success(false) : Result<bool>::Failure(printed.Error());
}

} // namespace

Result<bool> OpenCommandletLevel(ShellCommandletContext& context, StringView command,
                                 StringView path) noexcept {
    LogicalPathFailure why;
    auto parsed = ParseLogicalPath(context.allocator, path, &why);
    if (!parsed) {
        return RefuseLevel(context,
                           "{}: '{}' is not a content path ({}); use /Game/<folder>/<name>\n",
                           command, path, LogicalPathErrorName(why.error));
    }

    auto found = FindCommandletAsset(context.assets.Service(), parsed.Value());
    if (!found) {
        return RefuseLevel(context, "{}: the level {} could not be looked up ({})\n", command, path,
                           ErrorCodeName(found.Error()));
    }

    const AssetIndexEntry* entry = found.Value();
    if (entry == nullptr) {
        return RefuseLevel(context, "{}: the level {} was not found\n", command, path);
    }

    if (entry->type != GeneratedType<LevelAsset>::Id()) {
        return RefuseLevel(context, "{}: {} is not a level\n", command, path);
    }

    AssetDiagnostic failure;
    if (auto opened = context.levels.Open(entry->id, &failure); !opened) {
        return RefuseLevel(context, "{}: the level {} could not be opened ({}, {})\n", command,
                           path, ErrorCodeName(opened.Error()), AssetDiagnosticName(failure.code));
    }

    // 창이 있는 셸의 첫 프레임이 하는 일이다.
    context.levels.UpdateWorldFrame(0.0);
    context.worldServices.Tick();
    return Result<bool>::Success(true);
}

} // namespace rocks::editor
