#pragma once

#include "IkRigGoalOffset.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class EditorPreviewViewport;
class IkRigEdits;
class IkRigPreviewSolver;
class IkRigState;

// 목표의 미리 보기 값을 끄는 일이다(Docs/Design/IkRig 6.9·6.11절). 끄는 동안에는 미리 보기만 바꾸고
// 끝낼 때 에셋에 한 번 쓴다. viewport의 gizmo와 세부 창의 숫자 칸이 창의 것 하나를 함께 쓰므로 두
// 끌기가 겹치지 않는다. 끄는 동안 rig나 고른 것이 다른 쪽(실행 취소 등)에서 바뀌면 쓰지 않고
// 끝난다. 읽기만 하는 rig이면 에셋에 쓰는 대신 놓은 값을 이 창의 미리 보기에만 남긴다. UI 스레드
// 전용이다.
//
// 사용 예:
//   if (!drag.CanBegin() || !drag.Begin(goals)) { return false; }
//   ...drag.Starts()의 값에서 움직인 것을 drag.Show(moved.View())로...
//   drag.End("Move Goals");      // 버리려면 Cancel()
//   drag.Update();               // 프레임마다, state.Update() 뒤
class IkRigGoalDrag final {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
    };

    explicit IkRigGoalDrag(Allocator& allocator) noexcept;
    ~IkRigGoalDrag() noexcept;

    IkRigGoalDrag(const IkRigGoalDrag&) = delete;
    IkRigGoalDrag& operator=(const IkRigGoalDrag&) = delete;

    void Start(const StartArgs& args) noexcept;
    // 끄는 값을 보일 미리 보기다. 둘 다 null이면 미리 보기 없이 끝낼 때 쓰기만 한다.
    void SetPreview(IkRigPreviewSolver* solver, EditorPreviewViewport* viewport) noexcept;
    // 끌던 것을 버리고 빌린 것을 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 에셋에 쓴 값이 미리 보기에 닿았으면 끌던 값을 놓고, 끊긴 끌기를 끝낸다.
    void Update() noexcept;

    bool IsActive() const noexcept {
        return isActive_;
    }

    // 다른 끌기가 없고, 앞에 쓴 값이 미리 보기에 닿았는지다. 읽기만 하는 rig도 끌 수 있다.
    bool CanBegin() const noexcept;
    // goals의 지금 값을 끌기의 시작으로 잡는다. 메시에 없는 본의 목표도 함께 잡는다. 시작하지
    // 못했거나 있는 목표가 하나도 없으면 거짓이다.
    bool Begin(Span<const Name> goals) noexcept;
    // 시작할 때의 값이다.
    Span<const IkRigGoalOffset> Starts() const noexcept {
        return starts_.View();
    }

    // 끊겼으면 끌던 것을 버리고 거짓이다. 끌고 있지 않아도 거짓이다.
    bool KeepsGoing() noexcept;

    // 목표들이 지금 놓일 값을 보인다. 오류: 끌고 있지 않거나 끊김 Cancelled, 할당 실패(끌기는
    // 이어진다).
    Result<void> Show(Span<const IkRigGoalOffset> offsets) noexcept;
    // 보인 값을 에셋에 쓰고 끝낸다. 보인 것이 없으면 쓰지 않는다. 실패는 IkRigEdits가 알린다.
    // 읽기만 하는 rig이면 쓰지 않고, 보인 값을 DropAll이나 rig를 다시 읽을 때까지 남긴다.
    void End(StringView title) noexcept;
    void Cancel() noexcept;
    // 끌던 것과, 읽기만 하는 rig에 남긴 값을 모두 버린다. 미리 보기는 에셋의 값으로 돌아간다.
    void DropAll() noexcept;

    // goal에 보이는, 아직 에셋에 없는 값이다. 없으면 null이다.
    const IkRigGoalOffset* Find(Name goal) const noexcept;

    // 끌지 않고 offsets를 에셋에 쓴다. 바뀌지 않으면 실행 취소 기록도 없다. 오류: 놓은 뒤
    // NotReady, IkRigEdits::EditGoals의 오류.
    Result<void> Write(Span<const IkRigGoalOffset> offsets, StringView title) noexcept;

private:
    bool IsInterrupted() const noexcept;
    void DropShown() noexcept;
    // 보인 값과 남긴 값을 미리 보기에 준다. 오류: 할당 실패(앞의 것이 남는다).
    Result<void> Hold(Span<const IkRigGoalOffset> offsets) noexcept;
    // 보인 값을 남긴 값에 합친다.
    Result<void> KeepShown() noexcept;
    void Redraw() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    IkRigPreviewSolver* solver_ = nullptr;
    EditorPreviewViewport* viewport_ = nullptr;
    Array<IkRigGoalOffset> starts_;
    Array<IkRigGoalOffset> shown_;
    // 읽기만 하는 rig에 놓은 값과, 그때의 rig 번호다.
    Array<IkRigGoalOffset> kept_;
    uint64 keptRevision_ = 0;
    // 시작할 때 본 번호다.
    uint64 rigRevision_ = 0;
    uint64 selectionRevision_ = 0;
    bool isActive_ = false;
    // 에셋에는 썼고 미리 보기는 아직 앞의 rig다. 그때까지 끌던 값을 둔다.
    bool isSettling_ = false;
};

} // namespace rocks::editor
