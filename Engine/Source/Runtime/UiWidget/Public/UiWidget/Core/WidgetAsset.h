#pragma once

#include <AssetRuntime/Package.h>
#include <UiWidget/Binding/WidgetBinding.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui {

class WidgetEventCatalog;
// 파생 Compile이 모은 트리·결합이다(WidgetAsset.cpp — 51.8절 UG4a 3항).
struct WidgetCompileSource;

// 파생 WidgetAsset 사슬의 최대 깊이다(자기 포함 — 넘으면 Compile이 CapacityExceeded).
inline constexpr usize MaxWidgetAssetChain = 32;

// 게임 화면의 원본 트리를 보관한다. Compile은 필드 바인딩과 트리 연결을 검증한다.
//
// 파생 에셋(Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md UG4a — UE 자식 위젯
// 블루프린트): parentAsset이 있으면 Compile이 사슬에서 처음 root 있는 트리(트리 주인)를 쓰고,
// 사슬의 이름 있는 slot 내용(WidgetTree::SetNamedSlotContent)을 같은 이름의 NamedSlotWidget에 넣은
// 병합 트리로 템플릿을 만든다. 결합·애니메이션은 사슬 위에서 아래 순서로 합친다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit WidgetAsset(Allocator& allocator) noexcept;
    Result<void> Initialize(ObjectRegistry& objects) noexcept;
    ObjectHandle Tree() const noexcept;
    // 부모 에셋이다(UE 부모 위젯 블루프린트 — Hard 참조라 함께 로드된다). 빈 handle이면 부모가
    // 없다. 자기 자신은 InvalidArgument다(먼 순환은 Compile이 InvalidArgument로 잡는다).
    Result<void> SetParentAsset(ObjectRegistry& objects, ObjectHandle parent) noexcept;
    ObjectHandle ParentAsset() const noexcept;
    // 애니메이션을 에셋의 하위 객체로 만들고 영속 ID를 할당한다.
    Result<RootRef<WidgetAnimation>> CreateAnimation(ObjectRegistry& objects,
                                                     StringView name) noexcept;
    Span<const ObjectHandle> Animations() const noexcept;
    void SetController(ClassRef<UserWidget> controller) noexcept;
    Result<void> AddBinding(WidgetBinding binding) noexcept;
    // 한 이벤트에 연결한 여러 메서드는 등록 순서대로 호출한다.
    // 모델 타입을 생략하면 현재 화면 컨트롤러가 원천이다.
    void SetViewModelType(TypeId model) noexcept;
    Result<void> AddPropertyBinding(WidgetPropertyBinding binding) noexcept;
    Result<void> AddEventBinding(WidgetEventBinding binding) noexcept;
    // 파생 에셋 오류(51.8절 UG4a 3항): 순환 부모·주인 위 트리 InvalidArgument, 사슬 깊이
    // CapacityExceeded, 없는 slot NotFound, 두 번 채움·원래 내용 있는 slot·안정 ID·이름 충돌
    // AlreadyExists, 컨트롤러가 사슬 컨트롤러의 파생이 아님 TypeMismatch.
    // diagnostic이 있으면 실패 때 원인 코드와 대상을 쓴다(51.9절 RUI 표 — 성공이면 그대로 둔다).
    Result<WidgetTemplate> Compile(ObjectRegistry& source, Allocator& allocator,
                                   const WidgetEventCatalog* events = nullptr,
                                   WidgetCompileDiagnostic* diagnostic = nullptr) const noexcept;

private:
    // 부모 사슬을 병합한 트리로 Compile한다.
    Result<WidgetTemplate> CompileDerived(ObjectRegistry& source, Allocator& allocator,
                                          const WidgetEventCatalog* events,
                                          WidgetCompileDiagnostic* diagnostic) const noexcept;
    // 모은 트리·결합으로 템플릿을 만든다(트리는 parts.treeObjects에 있다).
    static Result<WidgetTemplate>
    CompileFrom(ObjectRegistry& source, const WidgetCompileSource& parts, Allocator& allocator,
                const WidgetEventCatalog* events, WidgetCompileDiagnostic* diagnostic) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "templateTree") ObjectRef<WidgetTree> tree_;
    ROCKS_PROPERTY(ReadOnly, Name = "parentAsset") ObjectRef<WidgetAsset> parent_;
    ROCKS_PROPERTY(ReadOnly, Name = "animations") ObjectRefArray<WidgetAnimation> animations_;
    ROCKS_PROPERTY(Name = "controller") ClassRef<UserWidget> controller_;
    ROCKS_PROPERTY(Name = "bindings") Array<WidgetBinding> bindings_;
    ROCKS_PROPERTY(Name = "viewModelType") Guid viewModelType_ {};
    ROCKS_PROPERTY(Name = "propertyBindings") Array<WidgetPropertyBinding> propertyBindings_;
    ROCKS_PROPERTY(Name = "eventBindings") Array<WidgetEventBinding> eventBindings_;
};

} // namespace rocks::ui
