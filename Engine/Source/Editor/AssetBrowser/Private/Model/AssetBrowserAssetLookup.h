#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetBrowserModel;

// 목록 부품 키의 에셋 id다(폴더 카드·이름 짓는 중인 임시 항목·모르는 키는 null id). Asset Browser와
// 에셋 선택기가 같이 쓴다.
AssetId FindAssetOfViewKey(const AssetBrowserModel& model, uint64 key) noexcept;

} // namespace rocks::editor
