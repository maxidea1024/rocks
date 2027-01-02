#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetBrowserModel;
class EditorAssetSession;

// 목록 부품 키의 에셋 id다(폴더 카드·이름 짓는 중인 임시 항목·모르는 키는 null id). Asset Browser와
// 에셋 선택기가 같이 쓴다.
AssetId FindAssetOfViewKey(const AssetBrowserModel& model, uint64 key) noexcept;
// 저장할 변경이 있는 에셋인지다(타일과 목록의 별표). 열리지 않은 에셋과 저장할 수 없는 패키지는
// 거짓이다(셸의 저장 대상과 같다 — ShellAssetEditing::DirtyPackages).
bool HasUnsavedChanges(EditorAssetSession& session, AssetId asset) noexcept;

} // namespace rocks::editor
