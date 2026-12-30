#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class Application;
class Element;

// 열린 서랍 밖 누름을 알려 주는 관찰자다(Docs/Design/RocksStrata 20.15절·44.4.4절 — 상태 표시줄
// DrawerBar와 독 사이드바가 함께 쓴다). Start가 owner가 붙은 창의 Application에 누름 관찰자를
// 걸고, 누름마다 handler에 누름 경로를 준다(팝업 층은 연 요소로 건너간다 — 서랍에서 연 메뉴 안
// 누름의 경로에는 서랍이 든다). 누름은 이미 아래 요소에 갔다.
//
// 수명: UI 스레드 전용이다. 소멸자가 관찰을 끝낸다. 창이 먼저 사라져도 된다(약한 문맥). handler
// 안에서 Stop을 불러도 된다.
class ROCKS_TOOLELEMENTS_API OutsidePressWatcher final {
public:
    using Handler = Delegate<void(Span<const SharedPtr<Element>>)>;

    OutsidePressWatcher() noexcept = default;
    ~OutsidePressWatcher() noexcept;
    OutsidePressWatcher(const OutsidePressWatcher&) = delete;
    OutsidePressWatcher& operator=(const OutsidePressWatcher&) = delete;

    // 이미 보고 있으면 아무것도 하지 않는다. owner가 트리 밖이면 보지 않는다(바깥 누름 닫기만
    // 빠진다). 걸지 못하면 Warning을 남긴다.
    void Start(Element& owner, Handler&& handler) noexcept;
    void Stop() noexcept;
    bool IsWatching() const noexcept;

private:
    Handler handler_;
    // 관찰자를 건 Application이다.
    WeakPtr<Application*> app_;
    uint64 observer_ = 0;
};

} // namespace rocks::ui
