#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

class UserWidget;

// UserWidget 인스턴스 하나에 붙는 확장 객체다(Docs/Design/UiToolkit 5.4절 확장 행,
// 53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.1절 1항 — UE UUserWidgetExtension). outer는 그
// UserWidget이고 UserWidget이 저장하지 않는 참조로 가진다(실행 상태 — UE Transient). 에셋 확장
// 자료(WidgetAssetExtension)가 인스턴스 생성 때 만들거나 코드가 UserWidget::AddExtension으로
// 붙인다.
//
// 수명 hook은 UserWidget 사건과 같은 순서로 온다: OnInitialize(객체당 한 번) → OnPreConstruct →
// OnConstruct(Element를 만들 때마다) → OnDestruct(Element를 버릴 때). 기본 구현은 아무것도 하지
// 않는다. hook은 실패를 돌려주지 않는다 — 실패는 확장이 원인과 함께 Warning을 남긴다(UE hook도
// void다).
//
// 사용 예:
//   class ScoreExtension final : public UserWidgetExtension {
//       void OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept override { ... }
//   };
ROCKS_CLASS()
class ROCKS_UIWIDGET_API UserWidgetExtension : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit UserWidgetExtension(Allocator& allocator) noexcept;

    virtual void OnInitialize(ObjectRegistry& objects, UserWidget& owner) noexcept;
    virtual void OnPreConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept;
    virtual void OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept;
    virtual void OnDestruct(ObjectRegistry& objects, UserWidget& owner) noexcept;
};

} // namespace rocks::ui
