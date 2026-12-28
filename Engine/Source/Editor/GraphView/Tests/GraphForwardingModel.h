#pragma once

#include <Core/Delegate.h>
#include <GraphView/GraphMutatorModel.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewModelListener.h>

// 안 모델을 감싸 넘기는 시험 모델이다(Docs/Design/NodeGraph 11.4절 NG5c·NG5d1): 안 모델의 통지를
// 옮기고, commit 거부(실패한 commit 되돌리기 시험)와 닫힘 통지(Close — 세션 패키지 닫기 대역)를
// 시험이 고른다.
namespace rocks::editor::test {

class GraphForwardingModel final : public GraphViewModel, public GraphViewModelListener {
public:
    GraphForwardingModel(Allocator& allocator, const SharedPtr<GraphMutatorModel>& inner) noexcept
        : GraphViewModel(allocator), lastTitle(allocator), inner_(inner) {
    }

    ~GraphForwardingModel() noexcept override {
        if (listening_) {
            inner_->RemoveListener(*this);
        }
    }

    // 안 모델의 통지를 받기 시작한다.
    bool Listen() noexcept {
        listening_ = static_cast<bool>(inner_->AddListener(*this));
        return listening_;
    }

    // 듣는 쪽에 모델 닫힘을 알린다(안 모델은 그대로다).
    void Close() noexcept {
        NotifyClosed();
    }

    Result<GraphViewRead> Read() noexcept override {
        if (failReads) {
            return Result<GraphViewRead>::Failure(ErrorCode::NotReady);
        }

        return inner_->Read();
    }

    GraphEditResult Execute(const nodegraph::GraphCommandList& commands,
                            const Text& title) noexcept override {
        ++executes;
        lastTitle.Clear();
        (void)lastTitle.TryAppend(title.SourcePattern());
        if (readOnly) {
            return RejectedResult(CommandIssue::ReadOnly);
        }

        if (refuseExecutes) {
            return RejectedResult(CommandIssue::NotPermitted);
        }

        return inner_->Execute(commands, title);
    }

    GraphEditResult BeginInteraction(const Text& title,
                                     GraphInteractionOwner owner) noexcept override {
        lastTitle.Clear();
        (void)lastTitle.TryAppend(title.SourcePattern());
        return inner_->BeginInteraction(title, owner);
    }

    GraphEditResult
    UpdateInteraction(GraphInteractionOwner owner,
                      const nodegraph::GraphCommandList& commands) noexcept override {
        if (refuseUpdates) {
            return RejectedResult(CommandIssue::NotPermitted);
        }

        return inner_->UpdateInteraction(owner, commands);
    }

    GraphEditResult CommitInteraction(GraphInteractionOwner owner) noexcept override {
        ++commits;
        if (refuseCommits) {
            return RejectedResult(CommandIssue::NotPermitted);
        }

        const GraphEditResult result = inner_->CommitInteraction(owner);
        onCommit.ExecuteIfBound();
        return result;
    }

    GraphEditResult CancelInteraction(GraphInteractionOwner owner) noexcept override {
        return inner_->CancelInteraction(owner);
    }

    GraphInteractionOwner InteractionOwner() const noexcept override {
        return inner_->InteractionOwner();
    }

    GraphEditResult Undo() noexcept override {
        return inner_->Undo();
    }

    GraphEditResult Redo() noexcept override {
        return inner_->Redo();
    }

    bool CanUndo() const noexcept override {
        return inner_->CanUndo();
    }

    bool CanRedo() const noexcept override {
        return inner_->CanRedo();
    }

    bool IsReadOnly() const noexcept override {
        return readOnly || inner_->IsReadOnly();
    }

    nodegraph::GraphIdSource* Ids() noexcept override {
        return inner_->Ids();
    }

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override {
        NotifyChanged(batch, own);
    }

    void OnModelClosed() noexcept override {
        NotifyClosed();
    }

    // 읽기가 실패한다(다시 읽을 수 있을 때 화면이 따라잡는지 보는 시험).
    bool failReads = false;
    // commit을 거부한다(bracket은 열어 둔다).
    bool refuseCommits = false;
    // 참이면 UpdateInteraction이 NotPermitted 거부다.
    bool refuseUpdates = false;
    uint32 commits = 0;
    // commit이 끝난 직후 부른다(통지 안에서 화면을 바꾸는 호스트 대역).
    Delegate<void()> onCommit;
    // Execute를 거부한다(NotPermitted — 노드 생성 메뉴 실행 실패 시험).
    bool refuseExecutes = false;
    uint32 executes = 0;
    // 마지막 Execute 제목 원문이다.
    String lastTitle;
    // 읽기 전용으로 보인다(안 모델은 그대로).
    bool readOnly = false;

private:
    SharedPtr<GraphMutatorModel> inner_;
    bool listening_ = false;
};

} // namespace rocks::editor::test
