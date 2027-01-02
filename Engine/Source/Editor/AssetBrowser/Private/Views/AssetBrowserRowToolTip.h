#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserRowHost;

// 자산 행의 툴팁이다(Docs/Design/RocksStrata 22.5.3절 — UE SAssetThumbnail의 툴팁과
// SAssetViewItem::CreateToolTipWidget). 에셋은 이름, 형식, 상태, 구분선, 안내 글이고 Ctrl + Alt를
// 누르는 동안 안내 글 자리에 경로를 보인다. 폴더는 이름, "Folder", 구분선, 경로다. owner는 툴팁을
// 가진 행으로 글꼴 크기를 정한다. 툴팁을 열 때마다 만들므로 지금 값을 보인다. 오류: 모르는 키
// NotFound, 할당 실패, 셰이핑 오류.
Result<SharedPtr<ui::Element>> MakeAssetRowToolTip(const ui::Element& owner, Allocator& allocator,
                                                   const AssetBrowserRowHost& host,
                                                   uint64 key) noexcept;

} // namespace rocks::editor
