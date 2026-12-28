#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushEffect.h"

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainHoleStroke.h>

namespace rocks {

class TerrainEditorHoleMasks;
class TerrainToolTarget;

// 구멍을 내고 메우는 붓이다(Docs/Design/Terrain 8.9.6절). 만들 때의 edit layer를 끝까지 쓴다.
// 구멍을 보일 수 없는 component를 하나라도 덮은 적용은 건너뛴다(UE). 칠 제한이 막은 component는
// 그대로 둔다(8.10.2절).
//
// 수명: target과 masks를 빌린다. 게임 스레드 전용이다.
class TerrainHoleEffect final : public TerrainBrushEffect {
public:
    TerrainHoleEffect(TerrainToolTarget& target, TerrainEditorHoleMasks& masks) noexcept;

    StringView Title() const noexcept override;
    Result<void> Apply(const TerrainBrushInput& input, TerrainChangeSink& sink) noexcept override;

    // input이 고칠 자리의 component가 모두 구멍을 보일 수 있는지다. 고칠 자리가 없으면 참이다.
    // 누르기 전에도 부른다. 오류는 TerrainHoleStroke::FindComponents의 것이다.
    Result<bool> CanApply(const TerrainBrushInput& input) noexcept;

private:
    TerrainToolTarget& target_;
    TerrainEditorHoleMasks& masks_;
    TerrainHoleStroke stroke_;
    Array<ObjectHandle> components_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
