#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/Extensions/UserWidgetExtension.h>

namespace rocks::ui {

struct ViewModelViewData;
class WidgetModelConnections;

// UserWidget 인스턴스의 ViewModel 소스와 결합 실행이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.05-Uh1Design.ko.md 53.5.1절 3–5항 — UE UMVVMView). ViewModelAssetData가 있는 에셋의
// 인스턴스마다 하나 생긴다.
//
// 수명(UE UMVVMView::Construct·Destruct): Construct마다 소스를 준비하고(수동으로 설정한 소스는
// 그대로, CreateInstance는 UserWidget 아래 새 객체) 활성 결합을 정의 순서로 한 번씩 실행한 뒤
// OneTime이 아닌 결합의 통지를 구독한다. Destruct는 구독을 풀고 수동이 아닌 소스를 비운다.
// 소스가 비어 있으면 그 결합은 실행하지 않고 대상 값을 그대로 둔다 — 정의가 optional이 아니면
// 결합마다 한 번 Warning이다(UE MVVMView.cpp 697–713행).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetViewModels final : public UserWidgetExtension {
    ROCKS_GENERATED_BODY()

public:
    explicit WidgetViewModels(Allocator& allocator) noexcept;

    // 이름이 name인 정의의 소스를 model로 바꾼다(UE SetViewModel). Construct된 뒤면 옛 소스 구독을
    // 풀고 새 소스를 구독해 그 소스의 결합을 한 번씩 실행한다. 빈 handle은 소스를 비운다(결합은
    // 실행하지 않는다). 오류: 이름 없음 NotFound, Manual이 아니고 settable이 아닌 정의
    // InvalidArgument, model이 정의 클래스(파생 포함)가 아님 TypeMismatch, 죽은 handle은 그 오류.
    //
    // 사용 예:
    //   REQUIRE(models->SetViewModel(objects, "Health", health.Handle()));
    Result<void> SetViewModel(ObjectRegistry& objects, StringView name,
                              ObjectHandle model) noexcept;
    // model 클래스로 정의를 고른다(UE SetViewModelByClass). 맞는 정의가 없으면 NotFound, 둘
    // 이상이면 AlreadyExists다. 그 밖은 SetViewModel과 같다.
    Result<void> SetViewModelByType(ObjectRegistry& objects, ObjectHandle model) noexcept;
    // 지금 소스다(Construct 전이면 수동 소스만 — UE와 같다). 없는 이름은 NotFound다.
    Result<ObjectHandle> ViewModel(StringView name) const noexcept;
    // 지금 구독 중인 결합 수다(시험·진단).
    usize ActiveBindingCount() const noexcept;

    void OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept override;
    void OnDestruct(ObjectRegistry& objects, UserWidget& owner) noexcept override;

private:
    friend struct ViewModelInstanceSetup;

    // 정의 index의 소스를 바꾸고(구독·실행 포함) 수동 마커를 정한다.
    Result<void> SetSource(ObjectRegistry& objects, usize index, ObjectHandle model,
                           bool manual) noexcept;
    // 소스가 index인 결합을 실행하고(모두면 IndexNone) 구독을 다시 건다.
    Result<void> ConnectBindings(ObjectRegistry& objects, usize index) noexcept;
    // 결합 하나의 소스 handle이다(비었으면 빈 handle).
    ObjectHandle BindingSource(usize binding) const noexcept;

    ROCKS_PROPERTY(Transient, ReadOnly, Name = "sources") ObjectRefArray<Object> sources_;
    ROCKS_NATIVE() SharedPtr<const ViewModelViewData> view_;
    // 노드 칸 번호 → 트리 위젯 handle이다(약한 값 — 트리가 소유한다).
    ROCKS_NATIVE() Array<ObjectHandle> nodes_;
    ROCKS_NATIVE() Array<bool> manual_;
    ROCKS_NATIVE() Array<bool> warned_;
    ROCKS_NATIVE() SharedPtr<WidgetModelConnections> connections_;
    ROCKS_NATIVE() ObjectHandle owner_ {};
    ROCKS_NATIVE() bool constructed_ = false;
};

} // namespace rocks::ui
