#pragma once

#include "FoliageStepLevels.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <FoliageTools/Stroke/FoliageRowChanges.h>

namespace rocks {

class World;

// 획이나 명령 하나가 바꾼 식생의 되돌리기 단계다(Docs/Design/Foliage 11.3절). 바뀐 식생만 갖는다.
// 칸과 Actor를 만들고 지운 것은 각자의 단계가 갖고, 이 단계는 그 뒤에 기록한다. 되돌릴 때는
// 식생을 먼저 빼고, redo는 칸이 되살아난 뒤에 넣는다.
class FoliageChangeStep final : public editor::StructuralStep {
public:
    // 바꾸기 하나와 그 상태다. Change는 FoliageBlockChange, FoliageBaseChange, FoliageVolumeChange
    // 중 하나다.
    template <class Change>
    struct Entry {
        Change change;
        // 지금 바꾸기 전 쪽인지다. 되돌리면 참이다.
        bool isUndone = false;
        // 마지막 옮기기가 중간에 실패했는지다. 어느 쪽으로든 다시 옮겨야 한다.
        bool isPartial = false;
    };

    using BlockEntry = Entry<FoliageBlockChange>;
    using BaseEntry = Entry<FoliageBaseChange>;
    using VolumeEntry = Entry<FoliageVolumeChange>;

    // changes와 rows를 넘겨받아 만든다. 식생과 줄은 이미 after의 상태다. 오류: 칸이 없음, 할당
    // 실패.
    static Result<UniquePtr<editor::StructuralStep>>
    Make(World& world, Array<FoliageBlockChange>&& changes, FoliageRowChanges&& rows) noexcept;

    // Make가 부른다.
    FoliageChangeStep(World& world, Array<BlockEntry>&& blocks, Array<BaseEntry>&& bases,
                      Array<VolumeEntry>&& volumes, FoliageStepLevels&& levels) noexcept;

    Result<void> CheckApply() const noexcept override;
    // 옮기지 못한 묶음과 줄은 Error 로그를 남기고 지나간다. 첫 오류를 돌려준다.
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    void VisitPackageAnchors(editor::PackageAnchorVisitor& visitor) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // 칸을 바꾸고 끝난 칸의 것은 뺀다. 할당하지 않는다.
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    template <class Change>
    void ApplyEach(Array<Entry<Change>>& entries, bool toRedoSide, Result<void>& first) noexcept;
    // 바뀐 것이 있으면 참이다.
    template <class Change>
    static bool RemapEach(Array<Entry<Change>>& entries,
                          const editor::ObjectRemapTable& table) noexcept;

    World* world_ = nullptr;
    Array<BlockEntry> blocks_;
    Array<BaseEntry> bases_;
    Array<VolumeEntry> volumes_;
    FoliageStepLevels levels_;
    // 마지막 Apply가 옮긴 묶음과 줄의 수다. 중간에 실패한 것도 센다.
    usize changed_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
