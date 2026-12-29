#pragma once

#include <UiCore/ChildWindowService.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

// 창 하나의 자식 창 서비스다(Docs/Design/UiToolkit 33.27절). UiWindowSet::Add가 만들어 그 창
// Application에 달고, 창이 빠질 때 Detach한다. 그 뒤의 호출은 NotFound다.
class UiWindowChildService final : public ChildWindowService {
public:
    UiWindowChildService(UiWindowSet& windows, UiWindow& owner) noexcept;

    Result<ChildWindowId> OpenChild(ChildWindowRequest&& request,
                                    const SharedPtr<Element>& content) noexcept override;
    Result<void> CloseChild(ChildWindowId id) noexcept override;
    Result<void> RevealChild(ChildWindowId id) noexcept override;
    void Detach() noexcept;

private:
    UiWindowSet* windows_;
    UiWindow* owner_;
};

} // namespace rocks::ui
