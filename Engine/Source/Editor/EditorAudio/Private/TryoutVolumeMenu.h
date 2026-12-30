#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>

namespace rocks::editor {

class MenuRegistry;
class TryoutAudio;

// Tryout viewport 툴바의 Settings 메뉴 맨 위에 Volume 줄을 더한다(Docs/Design/AudioSystem 3.60c.3절
// — UE CreatePIESettingsSubmenu의 Volume). allocator와 tryout은 돌려준 소유자를 놓고 메뉴가 닫힐
// 때까지 산다. 오류: 등록부의 오류.
Result<MenuOwnerToken> RegisterTryoutVolumeMenu(MenuRegistry& menus, TryoutAudio& tryout,
                                                Allocator& allocator, ModuleLease lease) noexcept;

} // namespace rocks::editor
