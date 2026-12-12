#pragma once

#include <UiCore/SystemModalService.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

// 창 하나의 시스템 모달 서비스다(Docs/Design/RocksStrata 23장 STD59). 그 창을 owner로
// UiWindowSet::PostSystemModal을 부른다. UiWindowSet::Add가 만들어 그 창 Application에 달고, 창이
// 빠질 때 Detach한다(그 뒤 Post는 NotFound — 서비스 사본이 남아도 빠진 창을 쓰지 않는다).
class UiWindowSystemModalService final : public SystemModalService {
public:
    UiWindowSystemModalService(UiWindowSet& windows, UiWindow& owner) noexcept;

    using SystemModalService::Post;
    Result<void> Post(SystemModalTask&& task, SystemModalDone&& then) noexcept override;
    void Detach() noexcept;

private:
    UiWindowSet* windows_;
    UiWindow* owner_;
};

} // namespace rocks::ui
