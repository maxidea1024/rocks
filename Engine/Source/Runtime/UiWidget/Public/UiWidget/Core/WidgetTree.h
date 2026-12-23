#pragma once

#include <Core/Containers/HashMap.h>
#include <UiFramework/Application/Platform.h>
#include <Object/StructRefArray.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Core/WidgetNamedSlotBinding.h>

namespace rocks::ui {

class TextShaper;

// 화면 한 개에 속한 위젯을 생성하고 루트와 안정 ID 색인을 관리한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetTree final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WidgetTree(Allocator& allocator) noexcept;

    // 생성 결과의 임시 루트는 슬롯 또는 트리 루트에 연결할 때까지 유지한다.
    Result<RootRef<Widget>> ConstructWidget(ObjectRegistry& objects, TypeId type,
                                            StringView name) noexcept;
    Result<void> SetRoot(ObjectRegistry& objects, ObjectHandle widget) noexcept;
    // 이 트리에서 새로 만드는 텍스트 위젯이 사용할 서비스다. 게임이나 에디터 화면별로
    // 서로 다른 로캘과 글리프 아틀라스를 연결할 수 있다. 이미 구성한 레이블은 기존 서비스를 쓴다.
    void SetTextShaper(const SharedPtr<TextShaper>& shaper) noexcept;
    const SharedPtr<TextShaper>& GetTextShaper() const noexcept;
    // 이 트리의 Widget이 쓸 글꼴 서비스다: 이 트리의 SetTextShaper 값, 없으면 이 트리를 든
    // UserWidget의 바깥 트리를 차례로 올라가 처음 있는 값이다(중첩 UserWidget·목록 엔트리 — UE는
    // 글꼴 서비스가 앱에 하나라 안쪽 위젯도 같은 것을 쓴다). 어디에도 없으면 null이다. Widget이
    // Element를 만들 때마다 부르므로 바깥 트리의 값은 안쪽을 만들기 전에만 넣으면 된다.
    //
    // 사용 예(Widget::BuildElement):
    //   auto shaper = tree.FindTextShaper(objects);
    //   if (!shaper) { return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady); }
    SharedPtr<TextShaper> FindTextShaper(ObjectRegistry& objects) const noexcept;
    // 네이티브 요소를 만들기 전에 창 호스트의 OS 서비스를 지정한다.
    void SetPlatform(Platform platform) noexcept;
    Platform GetPlatform() const noexcept;
    // 이 트리의 Widget이 쓸 OS 서비스다(FindTextShaper와 같은 순서 — 클립보드 함수가 하나라도 있는
    // 첫 트리의 값, 없으면 빈 값).
    Platform FindPlatform(ObjectRegistry& objects) const noexcept;
    ObjectHandle RootWidget() const noexcept;

    // 파생 WidgetAsset이 부모 트리의 이름 있는 slot에 넣을 내용이다(UE
    // UWidgetTree::NamedSlotBindings — Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md
    // UG4a 1항). widget은 이 트리에서 만든 Widget이고 root·slot·다른 slot 이름에 붙지 않아야 한다.
    // 같은 이름(ASCII 대소문자 무시)이 있으면 바꾸고, 빈 handle이면 그 이름의 항목을 지운다(없으면
    // 아무것도 하지 않는다). Compile이 부모 트리의 같은 이름 NamedSlotWidget에 넣는다.
    //
    // 오류: 빈 이름 InvalidArgument, 다른 트리의 Widget WrongContext, root이거나 slot에 붙었거나
    // 다른 이름에 이미 있음 AlreadyExists, 참조·할당 오류.
    Result<void> SetNamedSlotContent(ObjectRegistry& objects, StringView slot,
                                     ObjectHandle widget) noexcept;
    // slot 이름의 내용이다(없으면 빈 handle).
    ObjectHandle NamedSlotContent(StringView slot) const noexcept;
    // 저장 순서의 slot 내용이다(다음 변경까지 유효하다).
    const StructRefArray<WidgetNamedSlotBinding>& NamedSlotBindings() const noexcept;
    // 슬롯 순서의 깊이 우선 순회다(root 아래 다음에 이름 있는 slot 내용을 저장 순서로 — UE
    // UWidgetTree::ForEachWidget과 같다). false를 반환하면 즉시 중단한다.
    // 순회 중 구조를 바꾸려면 GetAllWidgets로 먼저 핸들의 스냅샷을 얻는다.
    // includeNested를 켜면 초기화된 자식 UserWidget의 내부 트리까지 방문한다.
    using Visitor = Delegate<Result<bool>(ObjectHandle)>;
    Result<void> ForEachWidget(ObjectRegistry& objects, const Visitor& visitor,
                               bool includeNested = false) const noexcept;
    Result<Array<ObjectHandle>> GetAllWidgets(ObjectRegistry& objects,
                                              bool includeNested = false) const noexcept;
    Result<ObjectHandle> FindWidget(ObjectRegistry& objects, StringView name) const noexcept;
    Result<ObjectHandle> FindWidget(ObjectRegistry& objects, const Element& element) const noexcept;
    Result<void> RemoveWidget(ObjectRegistry& objects, ObjectHandle widget) noexcept;
    Result<HashMap<Guid, ObjectHandle>> IndexWidgets(ObjectRegistry& objects) const noexcept;
    Result<ObjectHandle> FindWidget(ObjectRegistry& objects, Guid stableId) const noexcept;
    Result<void> AttachHost(ObjectRegistry& objects, const SharedPtr<Element>& host) noexcept;
    void DetachHost(ObjectRegistry& objects, Element& host) noexcept;
    // DetachHost를 두 단계로 나눈 것이다(Docs/Design/UiToolkit 21.4절 — 소멸자 규칙). 앞 단계는
    // 엔진 정리(호스트에서 Element 떼기)만 하고, 뒤 단계는 루트 Widget의 ReleaseElements(중첩
    // UserWidget의 OnDestruct 등 사용자 hook)를 부른다. 소멸자는 앞 단계만 하고 뒤 단계는 해체
    // 대기열에서 돌린다.
    void DetachHostElements(Element& host) noexcept;
    void ReleaseRootWidget(ObjectRegistry& objects) noexcept;

private:
    ROCKS_NATIVE() Platform platform_;
    ROCKS_NATIVE() WeakPtr<Element> host_;
    ROCKS_NATIVE() SharedPtr<TextShaper> textShaper_;
    ROCKS_PROPERTY(ReadOnly, Name = "rootWidget") ObjectRef<Widget> root_;
    ROCKS_PROPERTY(ReadOnly, Name = "namedSlotBindings")
    StructRefArray<WidgetNamedSlotBinding> namedSlotBindings_;
};

} // namespace rocks::ui
