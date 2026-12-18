#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/Extensions/UserWidgetExtension.h>
#include <UiWidget/ViewModel/ViewModelResolver.h>

namespace rocks::ui {

struct ViewModelViewData;
class WidgetModelConnections;

// UserWidget 인스턴스의 ViewModel 소스와 결합 실행이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.05-Uh1Design.ko.md 53.5.1절 3–5·10항 — UE UMVVMView). ViewModelAssetData가 있는 에셋의
// 인스턴스마다 하나 생긴다.
//
// 수명(UE UMVVMView::Construct·Destruct): Construct마다 수동으로 설정하지 않은 소스를 생성
// 방식대로 준비하고(CreateInstance는 UserWidget 아래 새 객체, GlobalCollection은 가장 가까운
// 전역 모음에서 찾기, PropertyPath는 UserWidget에서 경로 평가, Resolver는 해석기 Resolve,
// Context는 가장 가까운 조상 UserWidget의 같은 이름 소스) 활성 결합을 정의 순서로 한 번씩 실행한
// 뒤 OneTime이 아닌 결합의 통지를 구독한다. Destruct는 구독을 풀고 해석기 소스를 Release한 뒤
// 수동이 아닌 소스를 비운다. 소스가 비어 있으면 그 결합은 실행하지 않고 대상 값을 그대로 둔다 —
// 정의가 optional이 아니면 결합마다 한 번 Warning이다(UE MVVMView.cpp 697–713행).
//
// 따라 바뀜: Construct된 동안 전역 모음이 바뀌면 GlobalCollection 소스를, 조상 소스가 바뀌면
// Context 소스를 다시 정한다(수동으로 설정한 정의는 빼고). 이 인스턴스의 소스가 바뀌면 이것을
// 문맥으로 쓰는 자손에게 알린다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetViewModels final : public UserWidgetExtension {
    ROCKS_GENERATED_BODY()

public:
    explicit WidgetViewModels(Allocator& allocator) noexcept;

    // 이름이 name인 정의의 소스를 model로 바꾼다(UE SetViewModel). Construct된 뒤면 옛 소스 구독을
    // 풀고 새 소스를 구독해 그 소스의 결합을 한 번씩 실행한다. 빈 handle은 소스를 비우고 수동
    // 설정을 푼다(다음 Construct가 생성 방식대로 다시 준비한다). 오류: 이름 없음 NotFound, 설정할
    // 수 없는 정의(Manual이 아니고 settable이 아님, Context) InvalidArgument, model이 정의
    // 클래스(파생 포함)가 아님 TypeMismatch, 죽은 handle은 그 오류.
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
    // 이 인스턴스의 소스를 문맥으로 쓰는 자손 수다(시험·진단).
    usize ContextChildCount() const noexcept;

    void OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept override;
    void OnDestruct(ObjectRegistry& objects, UserWidget& owner) noexcept override;

private:
    friend struct ViewModelInstanceSetup;
    friend struct ViewModelSourcePreparation;

    // 정의 index의 소스를 바꾸고(구독·실행 포함) 수동 마커를 정한다. 해석기가 만든 옛 소스는 먼저
    // Release하고, 문맥 자손에게 알린다.
    Result<void> SetSource(ObjectRegistry& objects, usize index, ObjectHandle model,
                           bool manual) noexcept;
    // 소스가 index인 결합을 실행하고(모두면 IndexNone) 구독을 다시 건다.
    Result<void> ConnectBindings(ObjectRegistry& objects, usize index) noexcept;
    // 결합 하나의 소스 handle이다(비었으면 빈 handle).
    ObjectHandle BindingSource(usize binding) const noexcept;
    // 정의 index의 해석기가 만든 model을 Release한다.
    void ReleaseResolved(ObjectRegistry& objects, usize index, ObjectHandle model) noexcept;
    // 전역 모음 구독을 건다·푼다.
    void SubscribeCollection(ObjectRegistry& objects) noexcept;
    void UnsubscribeCollection(ObjectRegistry& objects) noexcept;
    // 전역 모음 알림 처리다(수동이 아닌 같은 (type, name) GlobalCollection 정의를 바꾼다).
    void OnCollectionChanged(ObjectRegistry& objects, TypeId type, StringView name,
                             ObjectHandle model) noexcept;
    // 소스가 바뀐 것을 문맥 자손에게 알린다(자손은 지금 소스 목록에서 자기 것을 고른다).
    void NotifyContextChildren(ObjectRegistry& objects) noexcept;
    // 조상 parent의 소스가 sources가 됐다(그 조상을 가리키는 문맥 정의를 따라 바꾼다).
    void OnContextSourceChanged(ObjectRegistry& objects, ObjectHandle parent,
                                Span<const ObjectHandle> sources) noexcept;
    // 문맥 조상 등록을 모두 푼다.
    void LeaveContextParents(ObjectRegistry& objects) noexcept;

    ROCKS_PROPERTY(Transient, ReadOnly, Name = "sources") ObjectRefArray<Object> sources_;
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "resolvers")
    ObjectRefArray<ViewModelResolver> resolvers_;
    ROCKS_NATIVE() SharedPtr<const ViewModelViewData> view_;
    // 노드 칸 번호 → 트리 위젯 handle이다(약한 값 — 트리가 소유한다).
    ROCKS_NATIVE() Array<ObjectHandle> nodes_;
    ROCKS_NATIVE() Array<bool> manual_;
    // 정의마다 소스를 해석기가 만들었는지다(Release 대상).
    ROCKS_NATIVE() Array<bool> resolved_;
    ROCKS_NATIVE() Array<bool> warned_;
    // 정의마다 문맥 조상 WidgetViewModels handle과 그 정의 번호다(Context가 아니면 빈 값).
    ROCKS_NATIVE() Array<ObjectHandle> contextParents_;
    ROCKS_NATIVE() Array<usize> contextIndices_;
    // 이 인스턴스를 문맥으로 쓰는 자손 WidgetViewModels handle이다(약한 값).
    ROCKS_NATIVE() Array<ObjectHandle> contextChildren_;
    ROCKS_NATIVE() SharedPtr<WidgetModelConnections> connections_;
    // 구독 중인 전역 모음(약한 handle)과 구독 handle이다.
    ROCKS_NATIVE() ObjectHandle collection_ {};
    ROCKS_NATIVE() DelegateHandle collectionSubscription_ {};
    ROCKS_NATIVE() ObjectHandle owner_ {};
    ROCKS_NATIVE() bool constructed_ = false;
};

} // namespace rocks::ui
