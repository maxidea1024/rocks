#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuRegistry.h>

namespace rocks::editor {

// 레벨 viewport 오른쪽 메뉴의 묶음 이름이다(Docs/Design/RocksStrata 42.13절 — 다른 모듈의 자리
// 대상).
inline constexpr StringView LevelViewportMenuAssetSection = "ActorAsset";
inline constexpr StringView LevelViewportMenuViewSection = "ActorView";
inline constexpr StringView LevelViewportMenuOptionsSection = "ActorOptions";
inline constexpr StringView LevelViewportMenuPreviewSection = "ActorPreview";
// 고른 것이 없을 때 메뉴의 묶음이다.
inline constexpr StringView LevelViewportMenuGeneralSection = "General";

// 그 메뉴의 동적 묶음이다(LevelViewportPanel::FillMenuSection이 채운다).
enum class LevelViewportMenuSection : uint8 {
    // Browse to Asset(s)·Edit(Outliner와 같다). 배치 하위 메뉴도 여기에 든다.
    Asset,
    // Focus Selected·Go Here·Move Camera to Object·Move Object to Camera.
    View,
    // Select Immediate Children·Edit·Visibility·Attach To·Detach(Outliner와 같다).
    Options,
    // Keep Simulation Changes(도는 게임의 Actor를 골랐을 때만).
    Preview,
    // Select All(고른 것이 없을 때의 메뉴).
    General
};

// owner로 LevelEditorActorMenuName과 LevelEditorEmptySelectionMenuName을 등록한다(UE
// FLevelEditorContextMenu). 묶음은 문맥 객체 LevelViewportPanel을 찾아 채운다(없으면 NotFound로 그
// 묶음만 빠진다). 오류는 등록부의 것이다.
Result<void> RegisterLevelViewportMenus(MenuRegistry& registry,
                                        const MenuOwnerToken& owner) noexcept;

} // namespace rocks::editor
