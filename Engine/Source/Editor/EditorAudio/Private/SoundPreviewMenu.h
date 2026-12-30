#pragma once

#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class SoundPreviewPlayer;

// 사운드 종류 문맥 메뉴에 더하는 묶음의 이름이다(UE "Playback").
inline constexpr StringView SoundPreviewMenuSection = "Playback";

// 묶음을 채울 때의 상태다.
struct SoundPreviewMenuState {
    // 하나만 골랐을 때 그 에셋이다(아니면 null id — Play가 꺼진다).
    AssetId asset{};
    // 고른 에셋이 재생 중이다(Play 대신 Restart).
    bool playing = false;
    // 재생 중인 다른 에셋이다(없으면 null id — "Stop ({Name})").
    AssetId other{};
};

SoundPreviewMenuState SoundPreviewMenuStateOf(const SoundPreviewPlayer& player,
                                              Span<const AssetId> selected) noexcept;

// 들을 수 있는 종류(SoundClip, SoundGraph, DialogueLine)의 문맥 메뉴 끝에 "Playback" 묶음을
// 더한다(Docs/Design/AudioSystem 3.60.5절 — UE AssetDefinition_SoundBase). 메뉴 이름은 공개 규칙
// (AssetKindMenuNames.h)으로 만든다. 모듈은 셸이 종류 메뉴를 등록하기 전에 시작하므로 종류
// 등록부에 이름을 묻지 않는다. player는 돌려준 소유자를 놓을 때까지 산다. 오류: 등록부의 오류.
Result<MenuOwnerToken> RegisterSoundPreviewMenus(MenuRegistry& menus, SoundPreviewPlayer& player,
                                                 ModuleLease lease) noexcept;

// 묶음 항목을 채운다: Play(고른 것이 재생 중이면 Restart)는 하나를 골랐을 때만 켜진다. Stop은 고른
// 것이 재생 중일 때 켜지고, 다른 사운드가 재생 중이면 그 이름을 보이는 "Stop ({Name})"이다.
// 오류: 문맥에 AssetContextMenuContext가 없으면 NotFound.
Result<void> FillSoundPreviewMenu(SoundPreviewPlayer& player, ui::MenuBuilder& menu,
                                  const MenuFillContext& context) noexcept;

} // namespace rocks::editor
