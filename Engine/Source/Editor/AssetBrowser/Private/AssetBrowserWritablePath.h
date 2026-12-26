#pragma once

#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditableContent.h>

namespace rocks::editor {

// path(논리 경로 텍스트 — 마운트 뿌리 "/Game"도 된다)의 마운트다. 배치에 없거나 경로 꼴이 아니거나
// 할당하지 못했으면 None이다(None은 쓸 수 없는 곳으로 다룬다).
inline AssetMount AssetBrowserMountOf(const ProjectLayout& layout, StringView path) noexcept {
    usize end = path.IsEmpty() ? 0 : 1;
    while (end < path.ByteCount() && path.Data()[end] != '/') {
        ++end;
    }

    auto mount = layout.ParseMount(path.SliceBytes(0, end));
    return mount ? mount.Value() : AssetMount::None;
}

// path가 쓸 수 있는 콘텐츠(`/Game`·프로젝트 플러그인)의 마운트 뿌리이거나 그 아래인지다(Asset
// Browser가 쓸 수 있는 곳 — 임포트·New Level·New Folder, Docs/Design/RocksStrata 23장 STD51·33.12절
// 4, AssetSystem 4.8절 9). 에셋 창·레벨의 판정 IsEditableContentMount와 같은 규칙이다. 모델 폴더가
// 있으면 AssetBrowserFolder::IsWritable을 쓴다.
//
// 사용 예:
//   if (!IsAssetBrowserWritablePath(session.Layout(), folder)) { /* 읽기 전용 */ }
inline bool IsAssetBrowserWritablePath(const ProjectLayout& layout, StringView path) noexcept {
    return IsEditableContentMount(layout, AssetBrowserMountOf(layout, path));
}

// path가 마운트 뿌리 꼴("/Game" — '/'로 시작하고 구성 요소가 하나)인지다.
inline bool IsAssetBrowserMountRoot(StringView path) noexcept {
    return path.ByteCount() > 1 && path.Data()[0] == '/' &&
           !path.SliceBytes(1, path.ByteCount() - 1).Contains("/");
}

} // namespace rocks::editor
