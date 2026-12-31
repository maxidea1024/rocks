#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class MenuRegistry;

// 다른 창의 오른쪽 클릭 메뉴에 Ask Assistant를 더한다. 고르면 그 창에서 고른 것을 붙인 채 Assistant
// 창의 입력 칸으로 간다. 받는 쪽(handlers)은 이 객체보다 오래 산다.
class AssistantAskMenus final {
public:
    struct Handlers {
        // Outliner다. 지금 레벨에서 고른 것을 붙인다.
        Delegate<void()> askSelection{};
        // Asset Browser다.
        Delegate<void(Span<const AssetId>)> askAssets{};
        // Output Log에서 고른 줄이다.
        Delegate<void(StringView)> askLog{};
    };

    explicit AssistantAskMenus(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 오류: 메뉴 등록부의 오류, 할당 실패.
    Result<void> Register(MenuRegistry& menus, StringView owner, Handlers&& handlers,
                          ModuleLease&& lease) noexcept;
    void Reset() noexcept;

private:
    Result<void> AddOutliner(MenuRegistry& menus) noexcept;
    Result<void> AddAssets(MenuRegistry& menus) noexcept;
    Result<void> AddLog(MenuRegistry& menus) noexcept;

    Allocator& allocator_;
    Handlers handlers_;
    MenuOwnerToken owner_;
};

} // namespace rocks::editor
