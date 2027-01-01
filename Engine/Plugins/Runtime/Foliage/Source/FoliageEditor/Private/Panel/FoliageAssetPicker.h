#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Meta/TypeSchema.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <Object/AssetId.h>

namespace rocks {

namespace editor {

class ShellAssetBrowsing;

} // namespace editor

namespace ui {

class MenuBuilder;

} // namespace ui

// 메뉴 안에 에셋 고르기를 넣는다. 하나를 누르면 chosen을 부른다. chosen은 메뉴를 닫는 일도 한다.
// 닫으면 고르기가 사라지므로 고른 것을 먼저 떠 둔다. 오류: 고르기를 만들 수 없음, 할당 실패.
Result<void> AddFoliageAssetPicker(ui::MenuBuilder& menu, Allocator& allocator,
                                   editor::ShellAssetBrowsing& browsing, Span<const TypeId> types,
                                   editor::AssetPickerFilter&& filter,
                                   Delegate<void(AssetId)>&& chosen) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
