#include <AssetDatabase/AssetIndex.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Platform/File.h>

// 에디터 에셋 세션의 폴더 만들기다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 3 —
// Asset Browser New Folder).
namespace rocks::editor {

Result<void> EditorAssetSession::AddFolder(StringView path) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 쓰기 구간이 쌓인 감시 변경을 먼저 반영한다(디스크에 이미 생긴 폴더를 기록으로 본다).
    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    return Service().Index().AddFolder(platform::PhysicalFileSystem(), path);
}

} // namespace rocks::editor
