#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class Element;

// 서랍이 받은 키보드 초점과 그 전 요소다(Docs/Design/RocksStrata 44.4.3절 2 — UE
// OnContentBrowserDismissed·OnOutputLogDismised). 열 때 Take, 닫을 때 Restore를 부른다. UI 스레드
// 전용이다.
class ROCKS_TOOLELEMENTS_API DrawerFocus final {
public:
    // 지금 초점을 기억하고 target으로 옮긴다. owner가 창에 붙지 않았으면 아무것도 하지 않는다.
    // 초점이 이미 target 안이면 그대로 둔다. 옮기지 못하면 Warning이다. drawer는 로그에 적을
    // 이름이다.
    void Take(const Element& owner, const SharedPtr<Element>& target, StringView drawer) noexcept;
    // 초점이 아직 body 안에 있으면 기억한 요소로 돌린다(그 요소가 창에 없으면 초점을 비운다).
    // body가 창에서 떨어지기 전에 부른다.
    void Restore(const Element& owner, const Element& body, StringView drawer) noexcept;
    // 기억한 요소가 닫히는 서랍 body 안이면 그 서랍(closing)이 기억한 요소를 대신 기억한다. 서랍
    // 둘이 함께 열릴 수 있는 자리에서, 닫히는 서랍의 Restore 앞에 남는 서랍 쪽에 부른다.
    void Inherit(const Element& body, const DrawerFocus& closing) noexcept;

private:
    WeakPtr<Element> previous_;
};

} // namespace rocks::ui
