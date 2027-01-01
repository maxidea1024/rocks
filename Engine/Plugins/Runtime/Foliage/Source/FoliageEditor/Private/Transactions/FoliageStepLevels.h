#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 되돌리기 단계가 고치는 칸들의 Level이다. 기록부가 어느 레벨을 고친 것으로 표시할지 여기서 안다.
// 칸은 되돌리면 없어질 수 있으므로 늘 있는 Level을 갖는다.
class FoliageStepLevels {
public:
    // cell(FoliageCellComponent)의 Level을 더한다. 이미 있으면 그대로다. 오류: World의 오류, 할당
    // 실패.
    Result<void> Add(World& world, ObjectHandle cell) noexcept;

    void Visit(editor::PackageAnchorVisitor& visitor) const noexcept;

    // Level이 끝났으면 아무것도 바꾸지 않고 Destroyed다(StructuralStep::RemapObjects의 약속).
    // 바뀐 것이 있으면 참이다.
    Result<bool> Remap(const editor::ObjectRemapTable& table) noexcept;

private:
    Array<ObjectHandle> levels_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
