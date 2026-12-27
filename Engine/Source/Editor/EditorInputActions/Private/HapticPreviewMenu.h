#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class HapticPreview;
class MenuOwnerToken;
class MenuRegistry;

// 진동 효과의 재생 묶음이다(에셋 문맥 메뉴와 편집기 툴바).
inline constexpr StringView HapticPreviewMenuSection = "HapticPlayback";

// 진동 효과의 에셋 문맥 메뉴와 창 툴바에 Play·Stop을 더한다(Docs/Design/InputActions 9.8절).
// preview는 owner를 놓을 때까지 산다. 오류: 메뉴 등록의 오류.
//
// 사용 예:
//   auto added = AddHapticPreviewMenus(menus, menuOwner_, preview_);
Result<void> AddHapticPreviewMenus(MenuRegistry& menus, const MenuOwnerToken& owner,
                                   HapticPreview& preview) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
