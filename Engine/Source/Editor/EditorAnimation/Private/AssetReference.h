#pragma once

#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 열린 에셋 from에 to를 적어도 저장할 수 있는지다. 마운트의 참조 방향을 본다
// (ProjectLayout::CanReference). 편집기 전용 참조도 같은 규칙을 따른다. 어기면 저장이
// CrossMountReference로 실패하므로 화면이 고르기 전에 거른다. 열려 있지 않은 from과 모르는 to는
// 거짓이다.
//
// 사용 예(에셋 칸):
//   edit.accepts = [...](AssetId graph) { return CanReferenceAsset(packages, own, graph); };
bool CanReferenceAsset(const EditorPackageSet& packages, AssetId from, AssetId to) noexcept;

} // namespace rocks::editor
