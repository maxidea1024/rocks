#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

// ViewModel 정의(생성 방식 Resolver)의 소스를 만들고 돌려받는 해석기다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.1절 7·10항 — UE UMVVMViewModelContextResolver).
// 정의는 클래스만 가리키고, 인스턴스 확장(WidgetViewModels)이 첫 Construct 때 그 클래스 객체를
// 하나 만든다(outer는 WidgetViewModels). 설정 값은 파생 클래스로 준다.
//
// 수명: Construct마다 Resolve를 한 번 부르고, Destruct(또는 수동 설정이 그 소스를 덮을 때) 그
// 결과마다 Release를 한 번 부른다. Resolve 결과가 정의 클래스 파생이 아니면 버리고 Warning이다.
// owner는 UserWidget handle이다(호출 중 그 UserWidget이 쓰기로 빌려져 있을 수 있어 참조 대신
// handle을 준다 — 읽기는 Resolve로 한다).
//
// 사용 예:
//   class PartyResolver final : public ViewModelResolver {
//       Result<ObjectHandle> Resolve(ObjectRegistry& objects, ObjectHandle owner,
//                                    TypeId type) noexcept override { ... }
//   };
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API ViewModelResolver : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelResolver(Allocator& allocator) noexcept;

    // owner의 type 소스를 돌려준다(UE CreateInstance). 기본 구현은 Unsupported다. 빈 handle은
    // "소스 없음"이다(정의가 optional이 아니면 결합마다 Warning).
    virtual Result<ObjectHandle> Resolve(ObjectRegistry& objects, ObjectHandle owner,
                                         TypeId type) noexcept;
    // Resolve가 돌려준 model을 돌려받는다(UE DestroyInstance). 기본 구현은 아무것도 하지 않는다.
    virtual void Release(ObjectRegistry& objects, ObjectHandle owner, ObjectHandle model) noexcept;
};

} // namespace rocks::ui
