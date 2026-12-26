#pragma once

#include "SocketFields.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks {

struct FieldSchema;

} // namespace rocks

namespace rocks::ui {

class EditableTextBox;
class Element;
class RotatorInputBox;
class VectorInputBox;

} // namespace rocks::ui

namespace rocks::editor {

class MeshSocketEditing;

// Socket Manager 탭의 소켓 Details 배치다(Docs/Design/MeshEditor 16.5절 6): 메시의 필드를 모두
// 숨기고 고른 소켓의 필드를 보인다. 하나를 고르면 Inspector의 필드 경로 행이고, 여럿이면 같은
// 값은 그 값, 다른 값은 "Multiple Values"인 칸을 직접 만든다. 행은 이 객체를 약하게 잡는다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   InspectorInstanceLayout instance;
//   instance.type = ObjectTypeIdOf<StaticMesh>();
//   instance.customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
//       layout.Get(), &SocketDetailsLayout::Customize);
class SocketDetailsLayout final : public EnableSharedFromThis<SocketDetailsLayout> {
public:
    SocketDetailsLayout(Allocator& allocator, SharedPtr<MeshSocketEditing> editing) noexcept;
    ~SocketDetailsLayout() noexcept;

    SocketDetailsLayout(const SocketDetailsLayout&) = delete;
    SocketDetailsLayout& operator=(const SocketDetailsLayout&) = delete;

    // 오류: 배치 기록·할당의 오류.
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 고른 소켓이 마지막으로 지은 것과 다르면 다시 짓게 하고, 같으면 칸의 값을 맞춘다.
    void Sync() noexcept;

    // 여럿을 골랐을 때 만든 칸이다(없으면 빈 값 — 시험).
    SharedPtr<ui::VectorInputBox> VectorBox(SocketField field) const noexcept;
    SharedPtr<ui::RotatorInputBox> RotationBox() const noexcept;
    SharedPtr<ui::EditableTextBox> TagBox() const noexcept;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    // 여럿이 함께 고치는 행이다.
    Result<void> AddSharedRow(InspectorLayoutBuilder& layout, const FieldSchema& schema,
                              SocketField field) noexcept;
    ElementResult MakeValue(Allocator& allocator, SocketField field) noexcept;
    ElementResult MakeVector(Allocator& allocator, SocketField field) noexcept;
    ElementResult MakeRotation(Allocator& allocator) noexcept;
    ElementResult MakeTag(Allocator& allocator) noexcept;
    bool IsChanged(SocketField field) const noexcept;
    void CommitTag(StringView text) noexcept;
    // 만든 칸에 지금 값을 보인다.
    void ShowValues() noexcept;

    Allocator& allocator_;
    SharedPtr<MeshSocketEditing> editing_;
    InspectorRefreshRequest refresh_;
    // 이번 짓기의 칸 재료다.
    InspectorRowUi rowUi_{};
    // 마지막으로 지은 소켓들이다.
    Array<uint32> shown_;
    // 태그 칸에 보인 글이다. 바꾸지 않은 확정을 가린다.
    String shownTag_;
    WeakPtr<ui::VectorInputBox> vectors_[SocketFieldCount];
    WeakPtr<ui::RotatorInputBox> rotation_;
    WeakPtr<ui::EditableTextBox> tag_;
};

} // namespace rocks::editor
