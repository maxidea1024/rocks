#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Transaction의 구조 단계 하나다(생성·삭제·Attach —
// Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.6절·17.11절 ST4c3b). 기록부는 World를
// 모른다: 구조 진입점(ST4c3c StructuralEdits)이 World 기록(`StructuralRecord`)을 이 인터페이스로
// 구현해 TransactionHistory::RecordStructural로 넘기고, 기록부는 값 단계와 같은 순서 규칙으로
// 적용한다(undo는 뒤에서부터, redo는 앞에서부터).
//
// 교환 상태는 기록부가 단계 칸에 둔다: 더할 때 "다시 할 쪽이 아님"(값 대상의 redoSide 거짓과
// 같다)이고, Apply가 성공할 때만 뒤집는다. 앞 방향에서 적용되지 않은 단계는 건너뛴다.
//
// 수명: Transaction이 소유하고 Transaction을 버릴 때(예산·redo 목록 해제·Reset) 부순다. 소멸자가
// "없음" 쪽의 hold를 놓는다(17.8절). TransactionHistory가 Registry보다 먼저 부서지므로 hold도
// Registry보다 먼저 놓인다. 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예(구조 진입점):
//   if (auto entered = history.CheckStructuralEntry(); !entered) { return entered; }
//   ... World를 바꾸고 기록을 만든다 ...
//   UniquePtr<StructuralStep> step = ...;
//   if (auto recorded = history.RecordStructural(step); !recorded) { ... 되돌린다 ... }
class StructuralStep {
public:
    virtual ~StructuralStep() = default;

    // 지금 적용할 수 있는지다(World Tick·hook 안이면 Busy — Cancel이 쓰기 전에 본다). 할당하지
    // 않고 아무것도 바꾸지 않는다.
    virtual Result<void> CheckApply() const noexcept = 0;

    // 쪽을 뒤집는다. toRedoSide는 적용 뒤의 교환 상태다(undo면 참 — 값 대상과 같다). 실패하면
    // 쪽은 그대로여야 한다(기록부가 교환 상태를 뒤집지 않는다).
    virtual Result<void> Apply(bool toRedoSide) noexcept = 0;

    // handle이 이 단계의 hold·부분 트리에 든 객체인지다(참조 기록 고정에서 뺀다 — 17.11절 A2).
    virtual bool Covers(ObjectHandle handle) const noexcept = 0;

    // 예산 계수다(15.5절 상자 수 — 스냅샷 byte는 따로 센다, 17.8절).
    virtual usize BoxCount() const noexcept = 0;

    // 이 단계가 만들거나 없애는 객체 handle이다(적용 통지의 되살린·없앤 목록 — 17.11절 c2). 기본은
    // 없음이다.
    virtual Span<const ObjectHandle> Objects() const noexcept {
        return {};
    }

    // 지금 Objects()가 있는 쪽인지다(적용이 성공한 뒤 기록부가 통지 목록을 고른다).
    virtual bool ObjectsPresent() const noexcept {
        return true;
    }

    // 지금 쥔 스냅샷 byte다(스냅샷 예산 — TransactionLimits::maxSnapshotBytes).
    virtual usize SnapshotBytes() const noexcept {
        return 0;
    }
};

} // namespace rocks::editor
