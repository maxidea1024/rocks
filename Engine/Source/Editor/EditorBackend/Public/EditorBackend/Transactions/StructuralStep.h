#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StepClaim.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class ObjectRemapTable;
class TransactionHistory;

// 구조 단계의 패키지 기준 객체를 받는다(StructuralStep::VisitPackageAnchors — 19장 19.3절).
class PackageAnchorVisitor {
public:
    virtual void Visit(ObjectHandle anchor) noexcept = 0;

protected:
    ~PackageAnchorVisitor() = default;
};

// 구조 단계 마지막 적용의 native 편집 데이터 결과다(Docs/Design/RocksStrata/40-PeerRequests.ko.md
// 40.6절 3 개정 7 — 구조 실패와 따로 센다).
struct StructuralNativeData {
    // 되살렸지만 native 편집 데이터를 읽지 못한 항목 수와 첫 오류다(객체는 있고 native 상태만 형이
    // 정한 빈 상태다 — 원인은 항목마다 Error 로그).
    usize failed = 0;
    ErrorCode error = ErrorCode::None;
};

// Transaction의 구조 단계 하나다(생성·삭제·Attach —
// Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.6절·17.11절 ST4c3b·c2 리뷰). 기록부는
// World를 모른다: 구조 진입점(ST4c3c StructuralEdits)이 World 기록을 이 인터페이스로 구현해
// TransactionHistory::RecordStructural로 넘기고, 기록부는 값 단계와 같은 순서 규칙으로
// 적용한다(undo는 뒤에서부터, redo는 앞에서부터).
//
// 교환 상태는 단계가 항목마다 쥔다: 기록부는 방향마다 늘 Apply를 부르고, 단계는 아직 목표 쪽이
// 아닌 항목만 옮긴다(같은 방향을 다시 불러도 같은 결과). 그래서 부분 실패 뒤 같은 방향을 다시
// 적용하면 남은 항목만 하고, 반대 방향은 옮긴 항목만 되돌린다.
//
// 적용 한 번의 순서(기록부): 모든 구조 단계 CheckApply → Prepare → (첫 쓰기) 단계마다 Apply →
// AppendChanged → 바꾼 것이 있으면 기록부 전체의 덮인 고정 놓기 → Finish.
//
// 수명: Transaction이 소유하고 Transaction을 버릴 때(예산·redo 목록 해제·Reset) 부순다. 소멸자가
// "없음" 쪽의 hold·고정을 놓는다(17.8절). TransactionHistory가 Registry보다 먼저 부서지므로 hold도
// Registry보다 먼저 놓인다. 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예(구조 진입점):
//   if (auto reserved = history.ReserveStructural(); !reserved) { return reserved; }
//   ... World를 바꾸고 기록을 만든다 ...
//   UniquePtr<StructuralStep> step = ...;
//   (void)history.RecordStructural(step);   // 확보한 뒤라 실패하지 않는다
class StructuralStep {
public:
    virtual ~StructuralStep() = default;

    // 지금 적용할 수 있는지다(World Tick·hook 안이면 Busy — Cancel이 쓰기 전에 본다). 할당하지
    // 않고 아무것도 바꾸지 않는다.
    virtual Result<void> CheckApply() const noexcept = 0;

    // 첫 쓰기 전 준비다(할당해도 된다 — World 기록은 "있음" 항목의 부분 트리를 다시 구해
    // Objects()를 맞춘다). 실패는 쓰기 전 실패다. 기본은 할 일이 없다.
    virtual Result<void> Prepare() noexcept {
        return Result<void>::Success();
    }

    // 항목마다 목표 쪽으로 옮긴다. toRedoSide는 적용 뒤의 교환 상태다(undo면 참 — 값 대상과
    // 같다). 이미 그 쪽인 항목은 아무것도 하지 않는다. 일부만 옮기고 실패할 수 있다(옮긴 것은
    // AppendChanged가 알린다).
    virtual Result<void> Apply(bool toRedoSide) noexcept = 0;

    // 마지막 Apply가 있음으로 바꾼 객체를 revived에, 없음으로 바꾼 객체를 removed에 붙이고 바꾼
    // 수(목록에 싣지 않는 변경 — 부착 — 포함)를 낸다(붙이기 실패와 관계없이). 기록부가 자리를
    // 확보해 둔다(Prepare 뒤 Objects() 합). 0보다 크면 기록부가 덮인 고정을 놓고 Finish를 부르며,
    // 실패한 Apply도 쓴 것으로 센다. 기본은 0이다.
    virtual usize AppendChanged(Array<ObjectHandle>& revived,
                                Array<ObjectHandle>& removed) const noexcept {
        (void)revived;
        (void)removed;
        return 0;
    }

    // 적용으로 객체를 바꾼 뒤, 기록부가 덮인 고정을 놓은 다음 부른다(World 기록은 여기서 회수한다).
    // RecordStructural도 더한 뒤 부른다. 기본은 할 일이 없다.
    virtual void Finish() noexcept {
    }

    // handle이 이 단계의 hold·부분 트리에 든 객체인지다(기록부 전체의 참조 기록 고정에서 뺀다 —
    // 17.11절 A2·c2 리뷰).
    virtual bool Covers(ObjectHandle handle) const noexcept = 0;

    // 이 단계가 쥔 고정(스냅샷 import 등) 중 covering이 덮는 것을 놓는다. 기본은 고정이 없다.
    virtual void ReleaseCoveredPins(const StructuralStep& covering) noexcept {
        (void)covering;
    }

    // 고정을 history의 지금 덮개(TransactionHistory::IsCovered)로 다시 잡는다(덮던 단계를 버린 뒤 —
    // 17.11절 c2 재검토). 기본은 고정이 없다.
    virtual void RefreshPins(const TransactionHistory& history) noexcept {
        (void)history;
    }

    // 이 단계가 바꾸는 패키지의 기준 객체를 visitor에 하나씩 준다(Docs/Design/RocksStrata/
    // 19-EditDocuments.ko.md 19.3절 — 기록부가 PackageDirtyTracker::PackageOf로 패키지를 찾아
    // 패키지 기록과 dirty를 둔다). 할당하지 않는다. 지운 객체 대신 늘 살아 있는 기준(지운 Actor의
    // Level, 지운 Component의 소유 Actor)을 준다. 같은 객체를 여러 번 줘도 된다. 기본은
    // 없음이다(내용 아닌 단계).
    virtual void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
        (void)visitor;
    }

    // 문서 내용을 바꾸는 단계인지다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.7절).
    // 거짓이면(선택 단계) 기록·적용이 TransactionEvent::contentChanged를 켜지 않아 문서 revision이
    // 오르지 않는다. 기본은 참이다.
    virtual bool ChangesContent() const noexcept {
        return true;
    }

    // 객체(hold·고정·덮개)를 건드리는 단계인지다(18.7절). 거짓이면 Covers·고정이 없어야 하고,
    // 기록부가 이 단계 때문에 기록부 전체의 덮인 고정 놓기·고정 다시 잡기를 돌지 않는다. 기본은
    // 참이다.
    virtual bool TouchesObjects() const noexcept {
        return true;
    }

    // 이 단계의 주인이 owner면 주인을 가리키는 참조와 쥔 기록을 놓고 참이다(TransactionHistory::
    // DetachSteps — 주인이 곧 사라진다). 뗀 단계의 적용은 아무것도 하지 않고, HasEffect는 거짓,
    // SnapshotBytes는 0이 된다. owner는 단계가 주인을 가리키는 것과 같은 타입의 포인터다. 기본은
    // 거짓이다. 기록부보다 먼저 사라지는 객체를 가리키는 단계(선택, 메시 도구)가 재정의한다.
    virtual bool DetachFrom(const void* owner) noexcept {
        (void)owner;
        return false;
    }

    // 적용하면 무엇이든 바꾸는 단계인지다(거짓이면 기록부가 효과 있는 단계가 없는 닫힌
    // Transaction을 목록에서 뺀다 — TransactionHistory::DetachSteps). 기본은 참이다.
    virtual bool HasEffect() const noexcept {
        return true;
    }

    // reload remap이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4 — 교체 구간 안에서
    // TransactionHistory::RemapObjects가 부른다). 쥔 handle을 모두 table.Map으로 바꾼다(pairs의
    // old는 새 handle로, ended는 빼거나 null로). 고정은 놓기만 한다 — 기록부가 끝에
    // RefreshAllPins로 새 handle에 다시 잡는다(바꾼 항목의 고정만 놓는다). 값은 쥔 handle을
    // 하나라도 바꿨거나 뺐는지다(기록부가 구간을 닫을 때 HistoryChanged를 낼지 정한다). 이을 수
    // 없게 된 항목은 빼고, 남은 것이 없으면 HasEffect가 거짓이 된다. 오류: 항목만 뺄 수 없으면
    // Destroyed(Level이 끝남 등 — 아무것도 바꾸지 않는다, 기록부가 구간 끝에 비운다), 할당 실패 등
    // 그 밖의 오류(기록부가 구간 끝에 비운다 — 일부만 바꿔도 된다). World 객체를 쥐지 않는 단계는
    // 무동작 성공(거짓)이다. 순수 가상이다(handle을 쥐는 단계가 빠뜨리지 않게).
    virtual Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept = 0;

    // RemapObjects(table)가 뺄 항목의 객체를 out에 더한다(아무것도 바꾸지 않는다). 뺀 객체는 다시
    // 만들어지지 않으므로 기록부가 본 걷기 앞에 물어 끝난 것으로 친다. 다른 기록에 그 handle이 남지
    // 않게 한다. 오류: 할당 실패. 기본은 없음이다.
    virtual Result<void> CollectDropped(const ObjectRemapTable& table,
                                        Array<ObjectHandle>& out) const noexcept {
        (void)table;
        (void)out;
        return Result<void>::Success();
    }

    // 예산 계수다(15.5절 상자 수 — 스냅샷 byte는 따로 센다, 17.8절).
    virtual usize BoxCount() const noexcept = 0;

    // 이 단계가 만들거나 없애는 객체 handle이다(통지 목록 확보의 크기 — 17.11절 c2). 기본은
    // 없음이다.
    virtual Span<const ObjectHandle> Objects() const noexcept {
        return {};
    }

    // 이 단계의 조작이 새로 만든 객체다(TransactionHistory::AppendCreated). 만든 Actor와
    // Component는 그 아래의 객체도 든다. 지우기와 옮기기는 비었다. 기본은 없음이다.
    virtual Span<const ObjectHandle> CreatedObjects() const noexcept {
        return {};
    }

    // 지금 쥔 스냅샷 byte다(스냅샷 예산 — TransactionLimits::maxSnapshotBytes).
    virtual usize SnapshotBytes() const noexcept {
        return 0;
    }

    // 마지막 Apply의 native 편집 데이터 결과다(40.6절 3 — 되살리기는 성공한 항목이라 구조 실패가
    // 아니다, 기록부가 TransactionOutcome::nativeDataFailed에 더한다). 기본은 실패 없음이다.
    virtual StructuralNativeData LastNativeData() const noexcept {
        return {};
    }

    // 이 단계가 건드리는 자리를 모두 낸다(15장 15.16절 4 — 고른 거래를 거꾸로 쓸 때 뒤의 거래와
    // 부딪히는지 본다). 기본은 패키지 기준 객체와 만든 객체(CreatedObjects)를 통째로 건드린다고
    // 본다. 지운 객체를 담던 목록처럼 함께 되돌아가야 하는 자리는 단계가 재정의해 낸다. 자리가
    // 없는 내용 단계는 부딪히지 않고, 같은 거래의 다른 변경을 되돌릴 때 함께 되돌린다. 오류: 할당
    // 실패, 지금 객체를 읽지 못한 오류.
    virtual Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept {
        struct Anchors final : PackageAnchorVisitor {
            explicit Anchors(StepClaimVisitor& target) noexcept : claims(target) {
            }

            void Visit(ObjectHandle anchor) noexcept override {
                claims.Visit(StepClaim{anchor, {}, StepClaimKind::Exists});
            }

            StepClaimVisitor& claims;
        };

        Anchors anchors(visitor);
        VisitPackageAnchors(anchors);
        for (const ObjectHandle created : CreatedObjects()) {
            visitor.Visit(StepClaim{created, {}, StepClaimKind::Exists});
        }

        return Result<void>::Success();
    }
};

} // namespace rocks::editor
