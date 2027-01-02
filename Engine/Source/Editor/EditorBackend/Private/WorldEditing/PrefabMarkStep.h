#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Prefab/PrefabOverride.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>

namespace rocks::editor::detail {

class PrefabMarkStore;

// 표지가 바뀐 인스턴스 노드 하나다.
struct PrefabMarkEntry {
    explicit PrefabMarkEntry(Allocator& allocator) noexcept
        : address(allocator), change(allocator) {
    }

    // 인스턴스의 World 안 열쇠와 그 Level이다.
    Guid instance;
    ObjectHandle level{};
    PrefabNodeAddress address;
    // 노드의 객체다. 고른 거래를 되돌릴 때 부딪힘을 보는 데만 쓴다.
    ObjectHandle object{};
    // 이 편집이 더하고 뺀 표지다.
    PrefabExplicitChange change;
    // 지금 편집 전 쪽인지다(undo한 뒤 참).
    bool redoSide = false;
};

// 편집이 바꾼 명시 override 표지의 기록이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절
// "명시 표지(E9)"). 값은 값 단계가 따로 되돌린다. 더하고 뺀 단위만 쥐므로 같은 노드의 다른 필드를
// 고친 기록과 순서를 바꿔 되돌릴 수 있다.
//
// 수명: 기록부가 소유하고 store보다 먼저 부순다. 소유 스레드 전용이다.
class PrefabMarkStep final : public StructuralStep {
public:
    PrefabMarkStep(Allocator& allocator, PrefabMarkStore& store) noexcept;

    Result<void> Add(PrefabMarkEntry&& entry) noexcept {
        return entries_.TryPushBack(Move(entry));
    }

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    Result<void> CheckApply() const noexcept override;
    // 항목마다 옮긴다. 옮기지 못한 항목(할당 실패)은 그대로 두고 첫 오류를 낸다. 레벨이 World에서
    // 빠져 표지가 없는 항목은 옮긴 것으로 본다.
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 표지를 바꾼 최상위 필드를 쓴다. 함께 기록한 값 단계와 같은 자리다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;
    // 객체가 끝나도 표지는 주소로 찾으므로 Destroyed를 내지 않는다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;
    usize SnapshotBytes() const noexcept override;

private:
    PrefabMarkStore& store_;
    Array<PrefabMarkEntry> entries_;
    // 마지막 Apply가 바꾼 항목 수다.
    usize changed_ = 0;
};

} // namespace rocks::editor::detail
