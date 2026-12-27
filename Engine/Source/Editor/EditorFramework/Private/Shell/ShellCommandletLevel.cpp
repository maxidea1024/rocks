// 명령이 쓸 레벨을 열고 저장한다(Docs/Design/RocksStrata 55.3절).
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
Result<const AssetIndexEntry*> FindCommandletAsset(EditorAssetSession& assets,
                                                   const LogicalPath& path) noexcept {
    using Found = Result<const AssetIndexEntry*>;
    AssetService& service = assets.Service();
    auto found = service.Index().FindByPath(path);
    if (found) {
        return found;
    }

    if (found.Error() != ErrorCode::NotFound) {
        return Found::Failure(found.Error());
    }

    auto aliases = service.Aliases(assets.Layout().MountOf(path));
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

// 창이 있는 셸이 프레임마다 하는 일이다. 편집 뒤에 미룬 것을 처리한다.
void UpdateCommandletWorld(ShellCommandletContext& context) noexcept {
    context.levels.UpdateWorldFrame(0.0);
    context.worldServices.Tick();
}

} // namespace

Result<bool> OpenCommandletLevel(ShellCommandletContext& context, StringView command,
                                 StringView path) noexcept {
    LogicalPathFailure why;
    auto parsed = context.assets.Layout().ParsePath(path, &why);
    if (!parsed) {
        return RefuseLevel(context,
                           "{}: '{}' is not a content path ({}); use /Game/<folder>/<name>\n",
                           command, path, LogicalPathErrorName(why.error));
    }

    auto found = FindCommandletAsset(context.assets, parsed.Value());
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

    UpdateCommandletWorld(context);
    return Result<bool>::Success(true);
}

Result<bool> SaveCommandletLevel(ShellCommandletContext& context, StringView command,
                                 StringView path) noexcept {
    // 서비스의 처리가 World에 남긴 일까지 끝나야 저장할 수 있다.
    UpdateCommandletWorld(context);
    context.levels.UpdateWorldFrame(0.0);
    AssetDiagnostic failure;
    if (auto saved = context.levels.Save(&failure); !saved) {
        return RefuseLevel(context, "{}: the level {} could not be saved ({}, {})\n", command, path,
                           ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::editor
