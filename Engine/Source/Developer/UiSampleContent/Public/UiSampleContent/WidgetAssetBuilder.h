#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/SlotPlacement.h>
#include <UiCore/StackLayout.h>
#include <UiWidget/Core/UserWidget.h>

// 견본 에셋을 코드로 짓는 명령이 함께 쓰는 도우미다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.5절 3항 — UiInventorySampleTools·UiConversationSampleTools). 부르는
// 쪽이 objects의 소유 접근 범위(ObjectAccessScope)를 열어 둔다.
//
// 사용 예(제목 하나가 든 화면):
//   ObjectAccessScope scope(objects.OwnerAccess());
//   WidgetAssetBuilder builder(objects);
//   if (auto opened = builder.Open(asset, ClassRef<ui::UserWidget>::Of<MyScreen>()); !opened) {
//       return opened;
//   }
//   auto root = builder.Add<ui::VerticalBoxWidget>({}, "Content");
//   auto title = root ? builder.Add<ui::TextLabelWidget>(root.Value(), "Title") : Move(root);
//   return title ? builder.Edit<ui::TextLabelWidget>(title.Value(), [](auto& value) noexcept {
//       return value.SetFontSize(28);
//   }) : Result<void>::Failure(title.Error());
//
// 스레드: objects의 소유 스레드다.
namespace rocks::commandlet_host {

// T의 도구 이름 name 필드 id다(없으면 빈 값 — 그 결합은 Compile에서 실패한다).
template <class T>
Guid FieldIdOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// T의 함수 name의 id다(없으면 빈 값).
template <class T>
Guid FunctionIdOf(StringView name) noexcept {
    for (const FunctionSchema& function : GeneratedType<T>::Schema().functions) {
        if (StringView(function.name.Data(), function.name.Size()) == name) {
            return function.id;
        }
    }

    return {};
}

// 고정 id 에셋 문구다(다시 써도 번역이 이어진다). 오류: Text::Localized의 오류.
ROCKS_UISAMPLECONTENT_API Result<Text> MakeAssetText(Guid id, StringView source) noexcept;

// asset(InputAction)을 누름 액션으로 채운다(Boolean, 이름은 고정 id 문구 displayName). 접근 범위는
// 스스로 연다. 오류: Resolve·Text 만들기 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BuildButtonAction(ObjectRegistry& objects,
                                                         ObjectHandle asset, Guid textId,
                                                         StringView displayName) noexcept;

// context(InputContext)에 액션 에셋 action(실효 id actionId)을 잇고 keys를 이 순서로 묶는다. 접근
// 범위는 스스로 연다. 오류: Resolve·참조·할당 오류.
ROCKS_UISAMPLECONTENT_API Result<void> BindActionKeys(ObjectRegistry& objects, ObjectHandle context,
                                                      ObjectHandle action, Guid actionId,
                                                      Span<const StringView> keys) noexcept;

// 위젯 에셋 하나를 짓는 동안 쓰는 트리·ViewModel 자료다. Open을 먼저 한 번 부른다. 실패하면 일부만
// 채워질 수 있다(부른 쪽은 그 패키지를 저장하지 않는다).
class ROCKS_UISAMPLECONTENT_API WidgetAssetBuilder {
public:
    explicit WidgetAssetBuilder(ObjectRegistry& objects) noexcept;

    // asset의 트리와 ViewModel 자료를 만들고 controller를 정한다. 오류: Resolve·확장 만들기 오류
    // (이미 지은 에셋이면 AlreadyExists).
    Result<void> Open(ObjectHandle asset, ClassRef<ui::UserWidget> controller) noexcept;

    // T Widget name을 만들어 parent의 마지막 자식으로 붙인다(빈 parent면 트리 root). layout이
    // 있으면 상자 칸(StackWidgetSlot)의 배치다.
    template <class T>
    Result<ObjectHandle> Add(ObjectHandle parent, StringView name,
                             const ui::StackSlot* layout = nullptr) noexcept {
        return AddWidget(parent, GeneratedType<T>::Id(), name, layout);
    }

    // 단추·테두리·오버레이처럼 여백과 두 축 정렬을 쓰는 칸에 붙인 child의 배치를 바꾼다. 부르지
    // 않으면 그 패널의 기본 배치다(Docs/Design/UiToolkit 53.17절). 오류: 붙이지 않은 child나 그런
    // 칸이 아니면 Resolve 오류, 잘못된 값이면 InvalidArgument.
    Result<void> Place(ObjectHandle child, const ui::SlotPlacement& placement) noexcept;

    // handle의 T에 apply(T&)를 부른다(apply는 Result<void>를 돌려준다).
    template <class T, class Apply>
    Result<void> Edit(ObjectHandle handle, Apply&& apply) noexcept {
        auto borrow = objects_.ResolveForWrite<T>(access_, handle);
        return borrow ? apply(*borrow.Value().Get().Value())
                      : Result<void>::Failure(borrow.Error());
    }

    // 직접 넣는(Manual) ViewModel 정의 하나를 더한다.
    Result<void> Define(Guid id, StringView name, TypeId type) noexcept;

    // 정의 source의 sourceField를 widget의 targetField에 잇는다(OneWay). conversion이 있으면
    // sourceField를 인자 하나로 받는 ViewModelConversions 함수다.
    Result<void> Bind(Guid id, Guid source, Guid sourceField, ObjectHandle widget, Guid targetField,
                      Guid conversion = {}) noexcept;

private:
    Result<ObjectHandle> AddWidget(ObjectHandle parent, TypeId type, StringView name,
                                   const ui::StackSlot* layout) noexcept;

    ObjectRegistry& objects_;
    ObjectAccessContext access_;
    ObjectHandle tree_{};
    ObjectHandle models_{};
};

} // namespace rocks::commandlet_host
