#pragma once

#include <UiFramework/Application/Application.h>

namespace rocks::ui::gallery {

// 끌기 후보 요소를 자기가 붙은 창의 Application에 등록해 둔다(Docs/Design/UiToolkit 36.3절 — 갤러리
// 후보는 메뉴 만들기 같은 한 지점이 아니라 요소가 트리에 붙을 때 등록한다). 요소의
// OnUiHostServicesChanged에서 Attach를, 소멸자에서 Detach를 부른다. 탭을 다른 창으로 띄우면 새
// 창 Application에 등록하고 이전 창에서는 뗀다. 자동 등록의 엔진 경로는 DT2(36.9절)다.
//
// 사용 예:
//   void OnUiHostServicesChanged() noexcept override {
//       Element::OnUiHostServicesChanged();
//       candidate_.Attach(*this);
//   }
class DragCandidateLink {
public:
    // element가 지금 붙은 Application에 등록한다(같으면 아무것도 하지 않는다). 등록 실패는 Warning.
    void Attach(Element& element) noexcept;
    // 등록한 Application에서 뗀다(그 Application이 사라졌으면 할 일이 없다).
    void Detach(const Element& element) noexcept;

private:
    WeakPtr<Application*> app_;
};

} // namespace rocks::ui::gallery
