#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class TypeRegistry;

namespace ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class ClassPickerList;

// 기반 타입의 하위 클래스 하나를 고르는 모달 창이다(Docs/Design/RocksStrata 56장 — UE
// SClassPickerDialog): [검색 상자], [클래스 목록], [Select] [Cancel].
//
// 사용 예:
//   auto dialog = SharedPtr<ClassPickerDialog>::TryMake(allocator, allocator, shaper, platform);
//   auto opened = dialog.Value()->Open(*button, types,
//       {.title = Loc("Demo.Pick", "Pick Layer Class"), .base =
//       ObjectTypeIdOf<TerrainEditLayer>()},
//       ClassPickerDialog::PickedCallback::CreateLambda([](TypeId type) noexcept { ... }));
//
// 수명: 열린 창이 이 객체를 쥔다. 열지 못하면 바로 버려도 된다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API ClassPickerDialog final
    : public EnableSharedFromThis<ClassPickerDialog> {
public:
    using PickedCallback = Delegate<void(TypeId)>;

    struct Args {
        Text title{};
        // 이 타입과 그 하위 클래스가 후보다(CollectClassChoices).
        TypeId base{};
        // 후보를 더 거른다. 여는 동안만 부른다.
        ClassChoiceFilter filter{};
    };

    ClassPickerDialog(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                      ui::Platform platform) noexcept;
    ~ClassPickerDialog();

    ClassPickerDialog(const ClassPickerDialog&) = delete;
    ClassPickerDialog& operator=(const ClassPickerDialog&) = delete;

    // from이 붙은 창 위에 연다. 고르고 닫으면 picked를 한 번 부른다. 취소하거나 창을 닫으면 부르지
    // 않는다. 한 번만 부른다(AlreadyExists). types는 여는 동안만 쓴다. 오류: 묶지 않은 picked
    // InvalidArgument, CollectClassChoices의 오류, 창을 만들거나 열지 못함. 실패하면 picked를
    // 부르지 않는다.
    Result<void> Open(const ui::Element& from, TypeRegistry& types, Args&& args,
                      PickedCallback&& picked) noexcept;

    // --- 시험용. 열기 전에는 null이다.
    ui::CustomDialog* Dialog() const noexcept;
    ClassPickerList* List() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeContent(Array<ClassChoice>&& choices) noexcept;
    Result<void> MakeDialog(Text&& title, const SharedPtr<ui::Element>& content) noexcept;
    void FocusSearch() noexcept;
    // 고른 것이 바뀌었다. Select 단추를 켜거나 끈다.
    void SelectionChanged() noexcept;
    // 두 번 누르기나 Enter다.
    void Confirm() noexcept;
    void Closed(int32 pressed) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SharedPtr<ClassPickerList> list_;
    SharedPtr<ui::CustomDialog> dialog_;
    PickedCallback picked_;
};

} // namespace rocks::editor
