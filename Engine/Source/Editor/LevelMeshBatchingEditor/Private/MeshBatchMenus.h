#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class MeshBatchCommands;
enum class MeshBatchOffReason : uint8;

// 네 메뉴에 더하는 묶음의 이름과 Build 메뉴 항목의 이름이다.
inline constexpr StringView MeshBatchMenuSection = "MeshBatches";
inline constexpr StringView MeshBatchUpdateLevelEntry = "UpdateMeshBatches";

// 레벨 에셋, prefab 에셋, Outliner, Build 메뉴에 묶음을 더한다(Docs/Design/RocksStrata 58.3절).
// 메뉴가 아직 등록되지 않았어도 된다. commands는 돌려준 소유자를 놓을 때까지 산다. 오류:
// 등록부의 오류.
Result<MenuOwnerToken> RegisterMeshBatchMenus(MenuRegistry& menus, MeshBatchCommands& commands,
                                              ModuleLease lease) noexcept;

// 레벨 에셋 메뉴의 묶음을 채운다. 할 수 없는 때면 비운다. 오류: 문맥에 AssetContextMenuContext가
// 없으면 NotFound(prefab 메뉴도 같다).
Result<void> FillLevelMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu,
                                    const MenuFillContext& context) noexcept;
// prefab 에셋 메뉴의 묶음을 채운다. 묶음 prefab이 아니면 비운다.
Result<void> FillPrefabMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu,
                                     const MenuFillContext& context) noexcept;
// Outliner 메뉴의 묶음을 채운다. 고른 것이 모두 묶음 Actor가 아니면 비운다.
Result<void> FillActorMeshBatchMenu(MeshBatchCommands& commands, ui::MenuBuilder& menu) noexcept;

// Build 메뉴 항목의 툴팁이다. 꺼졌으면 그 까닭이다.
Text MeshBatchUpdateToolTip(MeshBatchOffReason reason) noexcept;

} // namespace rocks::editor
