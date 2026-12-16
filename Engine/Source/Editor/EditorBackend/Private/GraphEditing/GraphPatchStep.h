#pragma once

#include <EditorBackend/GraphEditing/GraphEditSession.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <NodeGraph/GraphPatch.h>

namespace rocks::editor::detail {

// EditorBackend가 mutator에 넘기는 명령 출처 번호다(Docs/Design/NodeGraph 8.7절 — 출처 구분은
// CommandHeader::origin이 맡고 mutator bracket의 출처 배타는 기록부 배타 표지가 맡는다).
inline constexpr uint64 GraphBackendSource = 1;

// 그래프 patch 하나의 기록 단계다(Docs/Design/NodeGraph 8.7절). 적용은 세션 mutator의 Undo·Redo다.
// 객체를 붙잡지 않는 내용 단계이고(TouchesObjects 거짓, ChangesContent 참), 패키지 기준은 그래프
// 객체다. 세션은 이 단계보다 오래 산다(패키지 닫기는 기록부를 먼저 비운다 — GraphEditing).
class GraphPatchStep final : public StructuralStep {
public:
    GraphPatchStep(GraphEditSession& session, nodegraph::GraphPatch&& patch) noexcept;

    // 기록하지 못한 patch를 되돌린다(RecordStructural 실패 뒤 — 문서를 기록 전으로).
    Result<void> Revert() noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // 그래프 문서 patch라 World 객체 handle을 쥐지 않는다(Docs/Design/RocksStrata/
    // 15-Transactions.ko.md 15.13절 4 — 명시적 무동작).
    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override {
        return patch_.ApproximateBytes();
    }

private:
    GraphEditSession& session_;
    nodegraph::GraphPatch patch_;
    // 기록 때 세션 이력 세대다(다르면 낡은 단계 — CheckApply).
    uint64 epoch_ = 0;
    // 지금 되돌린 쪽인지다(undo 방향 적용 뒤 참 — 기록 직후는 적용된 쪽).
    bool redoSide_ = false;
    // 마지막 Apply가 문서를 바꿨는지다.
    bool changed_ = false;
};

} // namespace rocks::editor::detail
