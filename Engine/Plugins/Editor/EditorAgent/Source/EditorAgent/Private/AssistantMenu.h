#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

class AssistantParts;

// Assistant 창의 모양으로 메뉴를 여는 단추다. 메뉴의 내용은 열 때마다 fill이 채운다. parts는 이
// 요소보다 오래 산다.
class AssistantMenu final : public ui::MenuAnchor {
    ROCKS_UI_ELEMENT(AssistantMenu, MenuAnchor)

public:
    AssistantMenu(Allocator& allocator, const AssistantParts& parts) noexcept;
    ~AssistantMenu() noexcept override;

    // checksAtEnd면 체크를 줄 오른쪽 끝에 그린다.
    void SetFill(ui::MenuFill&& fill, bool checksAtEnd) noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;

    Allocator& allocator_;
    const AssistantParts& parts_;
    ui::MenuFill fill_;
    bool checksAtEnd_ = false;
};

} // namespace rocks::editor
