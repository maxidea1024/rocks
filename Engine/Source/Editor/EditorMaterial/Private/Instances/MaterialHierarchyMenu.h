#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class MenuOwnerToken;
class MenuRegistry;
class MenuFillContext;
class ShellExtensions;
struct MaterialHierarchyItem;

// 머티리얼 창과 인스턴스 창의 툴바 콤보 Hierarchy다(Docs/Design/MaterialEditor 15.5a절 — UE
// GenerateInheritanceMenu). 부모 사슬과 이 에셋의 인스턴스를 보이고, 누르면 그 창을 연다. 목록은
// 메뉴를 열 때마다 읽는다. UI 스레드 전용이다.
//
// 사용 예(창의 등록):
//   MaterialHierarchyMenu hierarchy(allocator, {.extensions = shell.extensions,
//                                               .kinds = shell.kinds});
//   (void)hierarchy.Register(menus, owner, {.toolBar = MaterialEditorToolBarName,
//                                           .section = MaterialEditorToolsSection,
//                                           .menu = MaterialEditorHierarchyMenuName});
//
// 수명: 등록한 메뉴 소유자를 놓을 때까지 산다.
class MaterialHierarchyMenu final {
public:
    struct Shell {
        const ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        // 창을 열지 못했을 때의 알림이다(null이면 로그만).
        EditorNotifications* notifications = nullptr;
    };

    struct Place {
        StringView toolBar;
        StringView section;
        // 콤보가 펼칠 메뉴의 이름이다.
        StringView menu;
        // 부모 사슬도 보인다(인스턴스 창).
        bool showsParents = false;
        // MenuEntryDesc::isShown이다(함수 창에는 콤보가 없다).
        Delegate<bool(const MenuFillContext&)> isShown{};
    };

    MaterialHierarchyMenu(Allocator& allocator, const Shell& shell) noexcept
        : allocator_(allocator), shell_(shell) {
    }

    MaterialHierarchyMenu(const MaterialHierarchyMenu&) = delete;
    MaterialHierarchyMenu& operator=(const MaterialHierarchyMenu&) = delete;

    // 메뉴와 콤보를 등록한다. 오류: 등록부의 오류.
    Result<void> Register(MenuRegistry& menus, const MenuOwnerToken& owner, Place place) noexcept;

    // asset의 메뉴를 채운다. 오류: 에셋 세션이 없으면 NotReady, 할당 실패.
    Result<void> Fill(ui::MenuBuilder& menu, AssetId asset, bool showsParents) noexcept;

    // type인 asset의 창을 연다. 열지 못하면 로그와 알림을 남긴다.
    void Open(TypeId type, AssetId asset) noexcept;

private:
    void AddItem(ui::MenuBuilder& menu, const MaterialHierarchyItem& item) noexcept;

    Allocator& allocator_;
    Shell shell_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
