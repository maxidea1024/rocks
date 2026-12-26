#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <EditorBackend/Documents/DocumentId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 선택 변경 방식이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.4절 — UE
// SelectElements·DeselectElements·SetSelection·ClearSelection).
enum class SelectionMode : uint8 {
    // 목록으로 바꾼다(SetSelection).
    Replace,
    // 없는 것을 끝에 붙인다(이미 있으면 자리를 바꾸지 않는다).
    Add,
    // 있는 것을 뺀다.
    Remove,
    // 있으면 빼고 없으면 끝에 붙인다.
    Toggle,
    // 모두 뺀다(handles는 쓰지 않는다).
    Clear
};

// 선택 변경 하나다. handles는 호출 동안만 유효하면 된다. 같은 handle이 여럿이면 처음 것만 쓴다.
struct SelectionEdit {
    SelectionMode mode = SelectionMode::Replace;
    Span<const ObjectHandle> handles{};
};

// 새로 고르려는 대상을 하나씩 거르는 함수다(51장 51.8절 — UE FEdMode::IsSelectionAllowed). 거짓이면
// 넣지 않는다. 한 명령에서 같은 대상을 두 번 물을 수 있고, 안에서 선택이나 문서를 바꾸면 안 된다.
using SelectionFilter = Delegate<bool(DocumentId, ObjectHandle)>;

// 선택 변경 결과다. skipped는 문서의 살아 있는 객체가 아니어서 넣지 않은 handle 수다(UE는 조용히
// 건너뛴다 — Rocks는 센다). 넣는 경우(Replace·Add·Toggle의 새 원소)만 센다 — Remove와 Toggle의 빼는
// 쪽은 죽은 handle을 세지 않는다.
// unselectable은 문서의 살아 있는 객체지만 EditDocument::IsSelectable이 거짓이라 넣지 않은 handle
// 수다(Level의 WorldSettings — Docs/Design/RocksStrata 41장 41.5절 1, 같은 handle은 한 번).
// refused는 선택 거르기(EditCommands::SetSelectionFilter — 51장 51.8절)가 거부해 넣지 않은 handle
// 수다(같은 handle은 한 번, 지금 골라져 있는 것은 묻지 않으므로 세지 않는다).
struct SelectionOutcome {
    usize added = 0;
    usize removed = 0;
    usize skipped = 0;
    usize unselectable = 0;
    usize refused = 0;
};

// 선택 통지의 원인이다. Undo는 기록부의 undo 방향 적용(Transaction Cancel 포함), Redo는 redo
// 방향이다. Reinstanced는 Sparks reload가 원소 객체를 새 객체·새 revision으로 바꿨다는 뜻이다
// (SelectionSet::Remap — handle이 같아도 Inspector가 새 스키마로 다시 짓는다).
enum class SelectionCause : uint8 {
    Command,
    Undo,
    Redo,
    Prune,
    Reinstanced
};

// 선택 통지 하나다. serial은 바뀐 뒤의 SelectionSet::Serial()이다.
struct SelectionEvent {
    uint64 serial = 0;
    SelectionCause cause = SelectionCause::Command;
};

} // namespace rocks::editor
