#pragma once

#include <AssetDatabase/LogicalPath.h>

namespace rocks::editor {

// path(논리 경로 텍스트)가 `/Game`이거나 그 아래인지다(Asset Browser가 쓸 수 있는 곳 — 임포트·New
// Level·New Folder, Docs/Design/RocksStrata 23장 STD51·33.12절 4). 마운트 뿌리 `/Game`도
// 참이다(ParseLogicalPath는 뿌리를 받지 않는다). 에셋 창·레벨의 마운트 판정
// `IsEditableContentMount`(EditorBackend — MaterialEditor 5.7절 ME1b4)와 같은 규칙이다.
//
// 사용 예:
//   if (!IsAssetBrowserGamePath(folder)) { /* 읽기 전용 */ }
inline bool IsAssetBrowserGamePath(StringView path) noexcept {
    return path == GameMount ||
           (path.StartsWith(GameMount) && path.ByteCount() > GameMount.ByteCount() &&
            path.Data()[GameMount.ByteCount()] == '/');
}

} // namespace rocks::editor
