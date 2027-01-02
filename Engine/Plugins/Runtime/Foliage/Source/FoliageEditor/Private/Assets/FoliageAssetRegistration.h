#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageEditNotice.h"
#include "FoliageTypeCreation.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks {

namespace editor {

struct AssetContextMenuContext;
struct AssetCreateArgs;
class AssetKindRegistry;
class EditorNotifications;
class MenuFillContext;
class MenuRegistry;
class ShellAssetBrowsing;
class ShellExtensions;

} // namespace editor

namespace ui {

class MenuBuilder;

} // namespace ui

// 식생 타입 두 종류와 Foliage Spawner를 Asset Browser에 등록한다(Docs/Design/Foliage 11.12절,
// 13.9절): 종류의 이름과 아이콘, 새로 만들기, 정적 메시의 메뉴에서 만들기, 썸네일. spawner를
// 레벨에 끌어 놓으면 그것을 쓰는 FoliageVolume이 생긴다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   ROCKS_RETURN_IF_ERROR(assets_.Register({.kinds = shell->AssetKinds(), ...}, context.Lease()));
//   ...
//   assets_.Release();
//
// 수명: 셸보다 먼저 Release하거나 부순다. UI 스레드 전용이다.
class FoliageAssetRegistration {
public:
    // 모두 등록이 끝날 때까지 산다.
    struct Shell {
        editor::AssetKindRegistry& kinds;
        editor::MenuRegistry& menus;
        editor::ShellExtensions& extensions;
        editor::EditorNotifications& notifications;
    };

    // 메시 종류의 에셋 메뉴다.
    static constexpr StringView MeshMenuName = "AssetBrowser.AssetContextMenu.StaticMesh";

    FoliageAssetRegistration() noexcept = default;
    ~FoliageAssetRegistration() noexcept;

    FoliageAssetRegistration(const FoliageAssetRegistration&) = delete;
    FoliageAssetRegistration& operator=(const FoliageAssetRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 종류나 메뉴나 썸네일을 등록하지 못함. 실패하면 아무것도 남지
    // 않는다.
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;
    // 이름을 짓는 중이던 요청도 끝낸다. 두 번 불러도 된다.
    void Release() noexcept;

    // meshes마다 그 옆에 타입을 만든다. 하나면 browsing에서 이름을 짓게 하고, 여럿이면 만든 것을
    // 보인다. browsing은 null일 수 있다. 하지 못한 것은 알린다.
    void CreateFromMeshes(Span<const AssetId> meshes,
                          editor::ShellAssetBrowsing* browsing) noexcept;

private:
    Result<void> RegisterKinds(const ModuleLease& lease) noexcept;
    Result<void> RegisterSpawner(const ModuleLease& lease) noexcept;
    Result<void> RegisterMenu(const ModuleLease& lease) noexcept;
    Result<void> RegisterThumbnails(editor::ShellExtensions& extensions,
                                    const ModuleLease& lease) noexcept;
    Result<void> FillMeshMenu(ui::MenuBuilder& menu,
                              const editor::MenuFillContext& context) noexcept;
    Result<void> BeginNaming(const AssetId& mesh, StringView folder, StringView name,
                             editor::ShellAssetBrowsing& browsing) noexcept;
    // 만들고, 하지 못했으면 알린다.
    Result<AssetId> Create(const FoliageTypeCreateArgs& args) noexcept;
    Result<AssetId> CreateSpawner(const editor::AssetCreateArgs& args) noexcept;
    void NotifyFailure(FoliageEditNoticeKind kind) noexcept;

    // 등록한 동안만 있다.
    editor::AssetKindRegistry* kinds_ = nullptr;
    editor::MenuRegistry* menus_ = nullptr;
    const editor::ShellExtensions* extensions_ = nullptr;
    editor::EditorNotifications* notifications_ = nullptr;

    editor::AssetKindToken kindTokens_[2];
    editor::AssetKindToken creationTokens_[2];
    editor::AssetKindToken spawnerKind_;
    editor::AssetKindToken spawnerCreation_;
    editor::MenuOwnerToken menuOwner_;
    editor::ShellExtensionToken thumbnails_;
    // 메시 하나에서 만들 때 이름을 기다리는 요청이다.
    editor::AssetBrowsingToken naming_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
