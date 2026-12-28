#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <LevelAssets/LevelBody.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks::editor::detail {

// 구조 기록(삭제, 생성의 undo)과 Actor 복제가 쓰는 그래프 한도다(Docs/Design/Terrain 19.4절).
// 기본값(객체 4096개)은 큰 지형 Actor 하나에도 모자라므로 레벨 본문과 같은 한도를 쓴다. 레벨
// 본문은 밖을 가리키지 않지만 여기서는 밖의 Actor와 에셋을 가리킨다.
inline ObjectGraphLimits MakeStructuralGraphLimits() noexcept {
    constexpr uint32 MaxImports = 1024 * 1024;
    ObjectGraphLimits limits = MakeLevelGraphLimits();
    limits.maxExternalReferences = MaxImports;
    return limits;
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
