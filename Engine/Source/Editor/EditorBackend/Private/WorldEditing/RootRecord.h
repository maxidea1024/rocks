#pragma once

#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor::detail {

// Actor 루트 지정의 구조 기록이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c3
// 개정 20 — 루트 없는 Actor에 SceneComponent를 더하면 루트로 둔다, UE USubobjectDataSubsystem::
// AddNewSubobject). (Actor, 전 루트, 뒤 루트)를 쥐고 적용이 redo면 뒤 루트로, undo면 전 루트로
// Actor::SetRootComponent를 한다. 이미 그 루트면 건너뛴다. Actor나 목표 루트가 살아 있지 않으면
// Warning 뒤 건너뛴다(다른 단계가 되살리면 다시 적용된다). 객체를 없애거나 되살리지 않아 덮개·통지
// 목록은 비어 있다. 소유 스레드 전용이고 World보다 먼저 부순다.
class RootRecord final : public StructuralStep {
public:
    RootRecord(World& world, ObjectHandle actor, ObjectHandle before, ObjectHandle after) noexcept;

    // CheckSettle이다(Tick·hook 안 Busy).
    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    // 마지막 Apply가 루트를 바꿨으면 1이다(통지 목록에 싣지 않는다).
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    // Actor·전·뒤 루트를 바꾼다(15장 15.13절 4). 하나라도 끝났으면 기록을 비우고, 그 뒤 적용은
    // 아무것도 하지 않는다. 실패하지 않는다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    bool HasEffect() const noexcept override {
        return !actor_.IsNull();
    }

    usize BoxCount() const noexcept override;
    // Actor다(19장 19.3절 — 루트는 Actor 패키지 안이다).
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // Actor의 루트 자리를 쓰고 전·뒤 루트에 기댄다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;

private:
    World& world_;
    ObjectHandle actor_;
    ObjectHandle before_;
    ObjectHandle after_;
    usize moved_ = 0;
};

} // namespace rocks::editor::detail
