#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/CopiedObject.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/AssetId.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks::editor {

// undo 기록 하나의 (객체, 최상위 필드) 칸이다(Docs/Design/RocksStrata/15-Transactions.ko.md
// 15.4절). 값 필드는 box, 강한 참조 필드는 reference가 기록이다(둘 중 하나 — 17.11절 ST4c3b).
struct TransactionField {
    explicit TransactionField(Allocator& allocator) noexcept : pins(allocator) {
    }

    Guid field{};
    // 기록 값 상자다(CaptureUndoValue — 교환 뒤에는 반대쪽 값을 담는다).
    UniquePtr<DetachedValue> box;
    // 강한 참조 필드의 기록이다(CaptureUndoReferences — 같은 교환 규칙).
    UniquePtr<UndoReferenceValue> reference;
    // reference가 담은 반대쪽 handle의 고정이다(17.11절 A2 — 기록부 전체의 구조 단계가 덮는
    // handle은 고정하지 않는다, c2 리뷰).
    Array<RootRef<Object>> pins;
    // 예산 계수다(값 상자 1, 참조 기록은 담은 서로 다른 non-null handle 수 — 최소 1, 고정할 때마다
    // 다시 센다).
    usize weight = 1;
    // 기록을 만든 편집의 일련번호다(EditBatch::serial — 잠정 기록의 짝).
    uint64 serial = 0;
    // 편집이 이 객체를 실제로 써서 확정됐다(잠정이면 거짓).
    bool confirmed = false;
    // Interactive 갱신에서 쓰였다(Commit이 확정한다).
    bool written = false;
};

// 객체 하나의 기록이다(UndoTarget 하나). redoSide는 교환 상태다: 거짓이면 상자가 기록 당시
// 값(되돌릴 쪽), 참이면 적용 뒤 값(다시 할 쪽)을 담는다(15.5절).
struct TransactionTarget {
    explicit TransactionTarget(Allocator& allocator) noexcept : fields(allocator) {
    }

    ObjectHandle object{};
    Array<TransactionField> fields;
    bool redoSide = false;
    // reload 때 이 객체가 없어서(구조 단계가 붙잡은 슬롯) 필드 기록을 지금 형에 묶지 못했다. 구조
    // 단계가 되살린 뒤 적용이 쓰기 직전에 묶는다(15.13절 3).
    bool needsRebind = false;
};

// 기록된 필드 하나의 자리다(TransactionHistory::CollectOpenFields).
struct RecordedFieldId {
    ObjectHandle object{};
    Guid field{};
};

// Transaction의 단계 하나다(17.11절 ST4c3b): 값 단계(targets — (객체, 필드)마다 첫 기록) 또는 구조
// 단계(structural). 구조 단계를 더하면 앞 값 단계가 봉인되고 이후 편집은 새 값 단계를 연다.
struct TransactionStep {
    explicit TransactionStep(Allocator& allocator) noexcept : targets(allocator) {
    }

    bool IsStructural() const noexcept {
        return structural.Get() != nullptr;
    }

    Array<UniquePtr<TransactionTarget>> targets;
    // 구조 단계다(교환 상태는 단계가 항목마다 쥔다 — StructuralStep).
    UniquePtr<StructuralStep> structural;
    // reload remap이 이 단계를 이미 바꾼 구간의 번호다. 두 거래가 함께 쥔 단계를 한 번만 바꾼다.
    uint64 remapPass = 0;
};

// Transaction이 단계 하나를 쥐는 자리다(15.16절). reversed면 이 거래를 적용하는 것이 단계를
// 되돌리는 것이다(고른 거래를 거꾸로 쓰는 거래가 원래 거래의 단계를 함께 쥔다). 교환 상태는 단계가
// 하나만 가지므로 두 거래의 적용이 어긋나지 않는다.
class TransactionStepLink {
public:
    TransactionStepLink(SharedPtr<TransactionStep>&& step, bool isReversed = false) noexcept
        : reversed(isReversed), step_(Move(step)) {
    }

    TransactionStepLink(const SharedPtr<TransactionStep>& step, bool isReversed) noexcept
        : reversed(isReversed), step_(step) {
    }

    TransactionStep* Get() const noexcept {
        return step_.Get();
    }

    TransactionStep& operator*() const noexcept {
        return *step_;
    }

    TransactionStep* operator->() const noexcept {
        return step_.Get();
    }

    const SharedPtr<TransactionStep>& Shared() const noexcept {
        return step_;
    }

    // 이 거래를 wantRedoSide 쪽으로 적용할 때 단계의 상자가 있어야 할 쪽이다.
    bool Side(bool wantRedoSide) const noexcept {
        return wantRedoSide != reversed;
    }

    // 예산을 이 거래가 세는지다. 함께 쥔 단계는 원래 거래가 센다. 원래 거래가 밀려나면 이쪽이 센다.
    bool CountsBudget() const noexcept {
        return !reversed || step_.UseCount() == 1;
    }

    bool reversed = false;

private:
    SharedPtr<TransactionStep> step_;
};

// Transaction이 건드린 패키지 하나의 기록이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절
// — UE FTransaction::FPackageRecord). 그 Transaction에서 그 패키지를 처음 표시하기 전의 dirty와
// 저장 수다. 적용 때 지금 값과 맞바꾼다(반대 방향용).
struct TransactionPackage {
    AssetId package{};
    bool wasDirty = false;
    uint64 saves = 0;
};

// undo·redo 단위 하나다(UE FTransaction — 15.2절). TransactionHistory가 만들고 소유한다. 기록은
// 순서 있는 단계 목록이고 적용은 단계마다 상자·참조 기록과 객체 값의 교환(CN-D28) 또는 구조
// 단계의 쪽 뒤집기다.
class ROCKS_EDITORBACKEND_API Transaction {
public:
    Transaction(Allocator& allocator, uint64 id) noexcept;

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    uint64 Id() const noexcept {
        return id_;
    }

    StringView Title() const noexcept {
        return title_.View();
    }

    StringView Context() const noexcept {
        return context_.View();
    }

    // 단계 수와 모든 값 단계의 대상 수다.
    usize StepCount() const noexcept {
        return steps_.Size();
    }

    usize TargetCount() const noexcept;

    // 예산 계수(15.5절 — 값 상자 1, 참조 기록은 handle 수, 구조 단계는 그 BoxCount)와 확정된 기록
    // 수(확정된 값 기록 + 구조 단계 수 — 0이면 빈 Transaction)다.
    usize BoxCount() const noexcept;
    usize ConfirmedCount() const noexcept;

    // object의 확정된 값 기록이 있는지다.
    bool HasEdit(ObjectHandle object) const noexcept;

    // 구조 단계가 지금 쥔 스냅샷 byte 합이다(17.11절 c2 예산).
    usize SnapshotBytes() const noexcept;

    // 객체를 건드리는 구조 단계(StructuralStep::TouchesObjects)가 있는지다 — 버릴 때 기록부 전체의
    // 고정을 다시 잡아야 하는지(18.7절 — 선택 단계만 있으면 거짓).
    bool HasStructural() const noexcept;

    // 기록하지 못한 필드가 있었다(받지 않는 참조 모양·할당 실패 — 그 필드는 되돌리지 못한다).
    bool IsIncomplete() const noexcept {
        return incomplete_;
    }

    // 건드린 패키지 기록이다(19.3절 — 추적기가 있을 때만, 첫 표시 순).
    Span<const TransactionPackage> Packages() const noexcept {
        return packages_.View();
    }

private:
    friend class TransactionHistory;

    Allocator& allocator_;
    uint64 id_ = 0;
    // 함께 쥔 단계의 원래 거래 가운데 가장 오래된 번호다(없으면 자기 번호 — 15.16절 9). 밀려난
    // 거래의 단계가 되찾을 bulk를 이 거래가 남아 있는 동안 버리지 않게 한다.
    uint64 oldestSource_ = 0;
    String title_;
    String context_;
    Array<TransactionStepLink> steps_;
    Array<TransactionPackage> packages_;
    // 열린 동안 복제한 객체의 짝이다(TransactionHistory::NoteCopies). 닫으면 비운다.
    Array<CopiedObject> copies_;
    bool incomplete_ = false;
    // packages_에 적지 못한 패키지가 있다(할당 실패 — TransactionHistory::PackageRange).
    bool packagesLost_ = false;
    // 열린 동안 기록 없이 바뀐 패키지가 있었다(TransactionHistory::MarkPackages — 19.3절). 버릴 때
    // 되돌리지 않고 적용 fence는 dirty로 둔다.
    bool outsideChange_ = false;
};

} // namespace rocks::editor
