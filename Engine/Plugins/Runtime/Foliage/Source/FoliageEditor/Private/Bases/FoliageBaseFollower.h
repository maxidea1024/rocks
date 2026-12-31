#pragma once

#include "../Selection/FoliageSelectionState.h"
#include "FoliageBaseIndex.h"
#include "FoliageBasePlan.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 바닥이 움직이거나 지워지면 그 위의 식생이 따라가게 한다(Docs/Design/Foliage 12장). Transaction을
// 닫기 직전에, 그 Transaction이 건드린 바닥만 본다. 고친 식생은 같은 Transaction에 들어가 되돌리기
// 한 번으로 함께 돌아온다. 식생 모드가 꺼져 있어도 한다.
//
// 기록 없이 움직인 바닥, 되돌리기와 다시 하기, 열 때 이미 어긋나 있던 바닥은 따라가지 않는다.
//
// 수명: world와 history를 빌리고 둘보다 먼저 없앤다. 스레드: 게임 스레드 전용이다.
class FoliageBaseFollower final : public editor::TransactionListener,
                                  public editor::TransactionClosingListener {
public:
    // canWrite는 레벨을 고칠 수 있는지를 답한다. 읽기 전용이면 거짓이다. selection은 비어 있지
    // 않다.
    FoliageBaseFollower(World& world, editor::TransactionHistory& history,
                        SharedPtr<FoliageSelectionState> selection,
                        Delegate<bool()>&& canWrite) noexcept;
    ~FoliageBaseFollower();

    FoliageBaseFollower(const FoliageBaseFollower&) = delete;
    FoliageBaseFollower& operator=(const FoliageBaseFollower&) = delete;

    // 기록부에 단다. 한 번만 부른다. 오류(달지 않는다): 할당 실패.
    Result<void> Attach() noexcept;

    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;
    void OnTransactionClosing(editor::TransactionHistory& history, uint64 id) noexcept override;

private:
    // 이 Transaction이 건드린 객체와 그 바깥 객체를 모두 out에 담는다.
    Result<void> CollectTouched(HashSet<ObjectHandle>& out) const noexcept;
    Result<void> Plan(const HashSet<ObjectHandle>& touched, FoliageBasePlan& out) noexcept;
    Result<void> PlanBase(const FoliageBaseCell& cell, const FoliageBaseStart& base,
                          bool hasCellMoved, const HashSet<ObjectHandle>& touched,
                          FoliageBasePlan& out) noexcept;
    // component나 그것이 붙은 부모, 그 Actor 가운데 touched에 든 것이 있는지다.
    bool IsTouched(ObjectHandle component, const HashSet<ObjectHandle>& touched) const noexcept;
    Result<void> Run(const FoliageBasePlan& plan) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    SharedPtr<FoliageSelectionState> selection_;
    Delegate<bool()> canWrite_;
    FoliageBaseIndex index_;
    // index_가 지금 열린 Transaction을 열 때의 것인지다.
    bool isReady_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
