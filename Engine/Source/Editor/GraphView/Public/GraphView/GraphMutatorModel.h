#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

// 에셋·기록부 없는 그래프 화면 모델이다(Docs/Design/NodeGraph 11.4절 GD-V1 — 부품 갤러리·시험·문서
// 없는 도구). 문서·배치 위에 GraphMutator를 세우고, 적용한 patch를 자체 undo 목록(undo 쪽·redo
// 쪽)에 둔다. 새 명령은 redo 쪽을 지운다. 등록표의 노드 종류 변경을 구독해 mutator에 반영하고 undo
// 목록을 비운다(재등록은 이력을 낡게 한다 — Warning 로그). 열린 bracket 중 등록표가 바뀌면 그
// bracket의 확정은 기록하지 않는다. mutator가 고장이면 읽기 전용이다.
//
// 수명: 문서·배치·등록표·id 공급원보다 먼저 부순다. 열린 bracket이 남은 채 부수면 취소한다.
// 소유 스레드 전용이다.
//
// 사용 예(갤러리):
//   auto model = GraphMutatorModel::TryMake(allocator, document, layout, registry, ids);
//   if (!model) { return Result<void>::Failure(model.Error()); }
//   canvas->SetModel(model.Value());
class ROCKS_GRAPHVIEW_API GraphMutatorModel final : public GraphViewModel,
                                                    private nodegraph::GraphChangeListener,
                                                    private nodegraph::NodeTypeRegistryListener {
public:
    // 모델을 만들고 mutator를 세운다(Initialize → Migrate — migration은 기록 없는 변경). 오류:
    // 문서가 불변식을 어김(GraphMutator::Initialize의 오류), Migrate 오류, 할당 실패.
    static Result<SharedPtr<GraphMutatorModel>> TryMake(Allocator& allocator,
                                                        nodegraph::GraphDocument& document,
                                                        nodegraph::GraphDocumentLayout& layout,
                                                        nodegraph::NodeTypeRegistry& registry,
                                                        nodegraph::GraphIdSource& ids) noexcept;

    // TryMake만 부른다(SharedPtr::TryMake가 공개 생성자를 요구한다).
    GraphMutatorModel(Allocator& allocator, nodegraph::GraphDocument& document,
                      nodegraph::GraphDocumentLayout& layout, nodegraph::NodeTypeRegistry& registry,
                      nodegraph::GraphIdSource& ids) noexcept;
    ~GraphMutatorModel() noexcept override;

    Result<GraphViewRead> Read() noexcept override;
    GraphEditResult Execute(const nodegraph::GraphCommandList& commands,
                            const Text& title) noexcept override;
    GraphEditResult BeginInteraction(const Text& title,
                                     GraphInteractionOwner owner) noexcept override;
    GraphEditResult
    UpdateInteraction(GraphInteractionOwner owner,
                      const nodegraph::GraphCommandList& commands) noexcept override;
    GraphEditResult CommitInteraction(GraphInteractionOwner owner) noexcept override;
    GraphEditResult CancelInteraction(GraphInteractionOwner owner) noexcept override;
    GraphInteractionOwner InteractionOwner() const noexcept override;
    GraphEditResult Undo() noexcept override;
    GraphEditResult Redo() noexcept override;
    bool CanUndo() const noexcept override;
    bool CanRedo() const noexcept override;
    bool IsReadOnly() const noexcept override;
    nodegraph::GraphIdSource* Ids() noexcept override;

    // undo 쪽·redo 쪽 patch 수다(시험·진단).
    usize UndoCount() const noexcept {
        return applied_;
    }

    usize RedoCount() const noexcept {
        return patches_.Size() - applied_;
    }

private:
    Result<void> Start() noexcept;

    // 변경 호출 앞 공통 검사다(통지 콜백 안 Busy, 고장 ReadOnly).
    bool CheckChange(GraphEditResult& result) const noexcept;
    // 적용한 patch를 undo 쪽 끝에 둔다(redo 쪽을 지운다 — 자리는 미리 잡았다).
    void Record(nodegraph::GraphPatch&& patch) noexcept;
    // mutator 호출 앞뒤다: 깊이를 세고(앞은 지금 등록표 세대를 돌려준다), 끝나면 미룬 undo 목록
    // 비우기와 고장 보고를 한다.
    uint64 BeginApply() noexcept;
    void EndApply() noexcept;
    // undo 목록을 비운다(Warning).
    void DropHistory() noexcept;
    // mutator가 고장 났으면 한 번 Error로 알린다.
    void ReportBroken() noexcept;

    void OnGraphChanged(const nodegraph::GraphChangeBatch& batch) noexcept override;
    void OnNodeTypesChanged(Span<const nodegraph::NodeTypeKey> keys) noexcept override;

    nodegraph::GraphDocument& document_;
    nodegraph::GraphDocumentLayout& layout_;
    nodegraph::NodeTypeRegistry& registry_;
    nodegraph::GraphIdSource& ids_;
    UniquePtr<nodegraph::GraphMutator> mutator_;
    Array<nodegraph::GraphPatch> patches_;
    usize applied_ = 0;
    bool listening_ = false;
    bool watching_ = false;
    // 이 모델의 호출 깊이다(그동안 온 통지는 own).
    uint32 applying_ = 0;
    // 등록표 변경 세대와 bracket을 연 세대다(다르면 확정을 기록하지 않는다).
    uint64 epoch_ = 0;
    uint64 bracketEpoch_ = 0;
    // 열린 bracket의 소유자다(11.4.8절 GD-V70).
    GraphInteractionOwner owner_ = nullptr;
    // 호출 중 등록표가 바뀌어 호출이 끝난 뒤 undo 목록을 비운다.
    bool dropPending_ = false;
    // 고장을 이미 알렸는지다.
    bool brokenReported_ = false;
};

} // namespace rocks::editor
