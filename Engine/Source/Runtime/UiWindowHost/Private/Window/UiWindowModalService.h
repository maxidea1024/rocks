#pragma once

#include <UiCore/ModalWindowService.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

// 창 하나의 모달 창 서비스다(Docs/Design/UiToolkit 41.3절). 그 창을 owner로 UiWindowSet::
// AddModalWindow·CloseModalWindow를 부른다. UiWindowSet::Add가 만들어 그 창 Application에 달고,
// 창이 빠질 때 Detach한다(그 뒤 호출은 NotFound — 서비스 사본이 남아도 빠진 창을 쓰지 않는다).
class UiWindowModalService final : public ModalWindowService {
public:
    UiWindowModalService(UiWindowSet& windows, UiWindow& owner) noexcept;

    Result<ModalWindowId> OpenModal(ModalWindowRequest&& request,
                                    const SharedPtr<Element>& content) noexcept override;
    Result<void> CloseModal(ModalWindowId id) noexcept override;
    void Detach() noexcept;

private:
    UiWindowSet* windows_;
    UiWindow* owner_;
};

} // namespace rocks::ui
