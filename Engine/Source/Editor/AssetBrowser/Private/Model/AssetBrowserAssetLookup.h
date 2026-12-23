#pragma once

#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;

} // namespace rocks

namespace rocks::editor {

class AssetBrowserModel;

// 목록 부품 키의 에셋 id다(폴더 카드·이름 짓는 중인 임시 항목·모르는 키·색인에서 사라진 에셋은 null
// id). Asset Browser와 에셋 선택기가 같이 쓴다.
AssetId FindAssetOfViewKey(Allocator& allocator, const AssetIndex& index,
                           const AssetBrowserModel& model, uint64 key) noexcept;

} // namespace rocks::editor
