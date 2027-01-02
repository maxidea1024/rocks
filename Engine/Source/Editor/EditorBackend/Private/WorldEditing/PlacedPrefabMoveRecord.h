#pragma once

#include "PlacedPrefabLookup.h"

#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor::detail {

// 옮긴 인스턴스 하나다. 자리는 World 좌표(cm)다.
struct PlacedPrefabMoveEntry {
    PlacedPrefabTarget target;
    Transform before{};
    Transform after{};
    // 지금 before에 있는지다(undo한 뒤 참).
    bool atBefore = true;
};

// 레벨에 놓은 prefab 인스턴스들을 통째로 옮긴 기록이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.17절 "옮기기(E4)"). 여러 개를 옮겨도 단계는 하나다. 적용할 때마다 열쇠로 찾으므로 그 사이
// 다시 펼쳤거나 펼치지 못해 보관한 배치도 옮긴다. 소유 스레드 전용이고 World의 prefab 서비스보다
// 먼저 부순다.
class PlacedPrefabMoveRecord final : public StructuralStep {
public:
    PlacedPrefabMoveRecord(Allocator& allocator, World& world,
                           const PlacedPrefabServices& services) noexcept;

    // target을 지금 자리에서 시작하는 항목으로 더한다. 오류: 배치가 없음 NotFound, 레벨 조회 오류,
    // 할당 실패.
    Result<void> Add(const PlacedPrefabTarget& target) noexcept;
    // 항목을 모두 transforms(항목 순서와 수가 같다)로 옮긴다. 하나라도 실패하면 이 호출이 옮긴 것을
    // 앞의 자리로 되돌리고 그 오류다.
    Result<void> MoveTo(Span<const Transform> transforms) noexcept;
    // 모두 처음 자리로 되돌린다. 첫 오류를 낸다.
    Result<void> Restore() noexcept {
        return Apply(true);
    }

    // 처음과 끝이 같은 항목을 뺀다. 남은 것이 없으면 기록할 것이 없다.
    void DropUnmoved() noexcept;

    Span<const PlacedPrefabMoveEntry> Entries() const noexcept {
        return entries_.View();
    }

    Result<void> CheckApply() const noexcept override;
    // 항목마다 옮긴다. 옮기지 못한 항목은 그대로 두고 첫 오류를 낸다. 이제 World에 없는 배치는 옮긴
    // 것으로 본다.
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 배치의 자리(Level, 배치 열쇠)를 쓴다. 같은 인스턴스를 놓거나 지우거나 옮긴 기록과 겹친다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;

private:
    // 배치를 to로 옮긴다. 배치가 없으면 NotFound다.
    Result<void> MovePlacement(const PlacedPrefabTarget& target, const Transform& to) noexcept;
    Result<void> MoveKept(const PlacedPrefabTarget& target, const Transform& to) noexcept;

    World& world_;
    PlacedPrefabServices services_;
    Array<PlacedPrefabMoveEntry> entries_;
    // 마지막 Apply가 옮긴 항목 수다.
    usize changed_ = 0;
};

} // namespace rocks::editor::detail
