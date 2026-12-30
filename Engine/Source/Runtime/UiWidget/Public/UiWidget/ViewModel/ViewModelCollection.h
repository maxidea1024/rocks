#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

// 전역 ViewModel 모음이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.1절
// 6·10항 — UE UMVVMViewModelCollectionObject). (클래스, 이름)마다 모델 하나를 강한 참조로 쥔다.
// 생성 방식 GlobalCollection 정의가 여기서 소스를 찾는다. UserWidget::SetViewModelCollection으로
// 화면에 주고, 게임은 UiWorld GameViewModelCollection이 viewport에 붙는 화면에 준다.
//
// 알림: OnChanged는 Add·Remove가 끝난 뒤 (type, name, 새 model — 빼면 빈 handle)로 한 번 온다.
// 처리기는 모음을 다시 읽지 않아도 되도록 바뀐 값을 받는다.
//
// 사용 예:
//   REQUIRE(collection->Add(objects, GeneratedType<PartyModel>::Id(), "Party", party.Handle()));
//   ObjectHandle found = collection->Find(GeneratedType<PartyModel>::Id(), "Party");
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ViewModelCollection final : public Object {
    ROCKS_GENERATED_BODY()

public:
    using ChangedSignature = void(TypeId type, StringView name, ObjectHandle model);

    explicit ViewModelCollection(Allocator& allocator) noexcept;

    // model을 (type, name)으로 더한다. 오류: 빈 이름·빈 model InvalidArgument, model 클래스가
    // type 파생이 아님 TypeMismatch, 같은 (type, name)이 있음 AlreadyExists, 죽은 model은 그 오류.
    Result<void> Add(ObjectRegistry& objects, TypeId type, StringView name,
                     ObjectHandle model) noexcept;
    // (type, name) 항목을 뺀다. 없으면 NotFound다.
    Result<void> Remove(ObjectRegistry& objects, TypeId type, StringView name) noexcept;
    // 정확히 같은 (type, name)의 모델이다(UE FMVVMViewModelContext 비교). 없으면 빈 handle이다.
    ObjectHandle Find(TypeId type, StringView name) const noexcept;
    // 항목 수다.
    usize Count() const noexcept;
    // 바뀜 알림이다(위 "알림").
    MulticastDelegate<ChangedSignature>& OnChanged() noexcept;

private:
    usize IndexOf(TypeId type, StringView name) const noexcept;

    ROCKS_PROPERTY(Transient, ReadOnly, Name = "models") ObjectRefArray<Object> models_;
    ROCKS_NATIVE() Array<TypeId> types_;
    ROCKS_NATIVE() Array<String> names_;
    ROCKS_NATIVE() MulticastDelegate<ChangedSignature> changed_;
};

} // namespace rocks::ui
