#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlacedPrefabLookup.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor::detail {

// Outliner가 보이는 인스턴스의 이름과 레벨 폴더다(PrefabPlacement::label, folderId).
struct PlacedPrefabListing {
    explicit PlacedPrefabListing(Allocator& allocator) noexcept : label(allocator) {
    }

    String label;
    Guid folder;
};

// 배치 하나의 바뀌기 앞뒤다.
struct PlacedPrefabListingEntry {
    explicit PlacedPrefabListingEntry(Allocator& allocator) noexcept
        : before(allocator), after(allocator) {
    }

    PlacedPrefabTarget target;
    PlacedPrefabListing before;
    PlacedPrefabListing after;
    // 지금 before인지다(undo한 뒤 참).
    bool atBefore = true;
};

// 레벨에 놓은 prefab 인스턴스들의 이름이나 폴더를 바꾼 기록이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "이름과 폴더(E10)"). 적용할 때마다 열쇠로 찾으므로 그 사이 다시
// 펼쳤거나 펼치지 못해 보관한 배치도 바꾼다. 소유 스레드 전용이고 World의 prefab 서비스보다 먼저
// 부순다.
class PlacedPrefabListingRecord final : public StructuralStep {
public:
    PlacedPrefabListingRecord(Allocator& allocator, World& world,
                              const PlacedPrefabServices& services) noexcept;

    // target의 이름과 폴더를 바꿀 항목을 더한다. label이나 folder가 null이면 그 값은 그대로다. 둘
    // 다 지금과 같으면 더하지 않는다. 오류: 배치가 없음 NotFound, 할당 실패.
    Result<void> Add(const PlacedPrefabTarget& target, const StringView* label,
                     const Guid* folder) noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    Result<void> CheckApply() const noexcept override;
    // 항목마다 쓴다. 쓰지 못한 항목은 그대로 두고 첫 오류를 낸다. 이제 World에 없는 배치는 쓴
    // 것으로 본다.
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 배치의 자리(Level, 배치 열쇠)를 쓴다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;

private:
    Result<void> Write(const PlacedPrefabTarget& target,
                       const PlacedPrefabListing& listing) noexcept;

    World& world_;
    PlacedPrefabServices services_;
    Array<PlacedPrefabListingEntry> entries_;
    // 마지막 Apply가 쓴 항목 수다.
    usize changed_ = 0;
};

// target의 지금 이름과 폴더를 out에 쓴다. 오류: 배치가 없음 NotFound, 할당 실패.
Result<void> ReadPlacedListing(const World& world, const PlacedPrefabServices& services,
                               const PlacedPrefabTarget& target, PlacedPrefabListing& out) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
