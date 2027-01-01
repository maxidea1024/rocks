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
#include <FoliageTools/Edit/FoliageCleanup.h>

namespace rocks {

class World;

// 칸의 자료를 통째로 맞바꾸는 되돌리기 단계다(Docs/Design/Foliage 11.6절). 정리가 쓴다. 적용할
// 때마다 지금 자료와 바꾼다. 고정한 사본을 넣으면, 정리 뒤에 늘어난 타입의 줄이 사라져 그 뒤의
// 획을 다시 할 수 없다.
class FoliageCellSwapStep final : public editor::StructuralStep {
public:
    // 칸 하나와 그 상태다.
    struct Entry {
        FoliageCellSwap swap;
        // 정리하기 전 쪽인지다. 만들었을 때와 되돌리면 참이다.
        bool isUndone = true;
    };

    // swaps를 넘겨받아 만든다. 아직 바꾸지 않는다. 처음 바꾸는 것도 Apply(false)다. 오류: 칸이
    // 없음, 할당 실패.
    static Result<UniquePtr<editor::StructuralStep>> Make(World& world,
                                                          Array<FoliageCellSwap>&& swaps) noexcept;

    // Make가 부른다.
    FoliageCellSwapStep(World& world, Array<Entry>&& entries, FoliageStepLevels&& levels) noexcept;

    Result<void> CheckApply() const noexcept override;
    // 바꾸지 못한 칸은 Error 로그를 남기고 지나간다. 첫 오류를 돌려준다.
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
    World* world_ = nullptr;
    Array<Entry> entries_;
    FoliageStepLevels levels_;
    // 마지막 Apply가 바꾼 칸의 수다.
    usize changed_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
