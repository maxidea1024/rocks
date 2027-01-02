#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class MenuOwnerToken;
class MenuRegistry;
class ShellExtensions;
struct AssetCreateArgs;
class MenuFillContext;

} // namespace rocks::editor

namespace rocks::plant {

// 식물 그래프의 인스턴스를 만든다(Docs/Design/Foliage 21.9절): 새 에셋 메뉴의 빈 인스턴스와, 그래프
// 에셋의 메뉴에서 그 그래프를 쓰는 인스턴스다. 소유 스레드 전용이다.
//
// 사용 예:
//   PlantInstanceCreation creation(allocator);
//   creation.Connect(extensions, notifications);
//   (void)creation.RegisterMenu(menus, owner);
//   auto made = creation.Create({.path = path, .type = ObjectTypeIdOf<PlantGraphInstance>()}, {});
//   creation.Release();
class PlantInstanceCreation final {
public:
    explicit PlantInstanceCreation(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 가리키는 것은 Release까지 산다.
    void Connect(editor::ShellExtensions& extensions,
                 editor::EditorNotifications& notifications) noexcept;
    void Release() noexcept;

    // 그래프 에셋의 메뉴에 항목을 더한다. owner가 놓이면 함께 풀린다. 오류: 메뉴 등록의 오류.
    Result<void> RegisterMenu(editor::MenuRegistry& menus,
                              const editor::MenuOwnerToken& owner) noexcept;

    // graph가 null이면 그래프를 정하지 않은 인스턴스다. 오류: CreatePlantAsset과 같다.
    Result<AssetId> Create(const editor::AssetCreateArgs& args, AssetId graph) noexcept;

    // graphs마다 그 옆에 하나씩 만든다. 하나뿐이고 browsing이 있으면 이름을 먼저 묻는다. 실패는
    // 알림으로 알린다.
    void CreateFrom(Span<const AssetId> graphs, editor::ShellAssetBrowsing* browsing) noexcept;

private:
    Result<void> FillMenu(ui::MenuBuilder& menu, const editor::MenuFillContext& context) noexcept;

    Allocator& allocator_;
    editor::ShellExtensions* extensions_ = nullptr;
    editor::EditorNotifications* notifications_ = nullptr;
    // 이름을 묻는 중인 만들기다.
    editor::AssetBrowsingToken naming_;
};

} // namespace rocks::plant
