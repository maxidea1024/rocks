#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 볼륨을 맞출 지형이다(Docs/Design/VirtualTexture 9.1.1절).
struct VolumeTerrain {
    Guid guid;
    // 정점 공간 → 월드다.
    Transform frame;
    // 첫 정점의 좌표와 칸 수다.
    IntVec2 firstVertex;
    IntVec2 quadCount;
};

// actor가 지형의 proxy면 그 지형을 찾는다. 지형이 아니거나, 등록된 component가 없어 맞출 칸이 없는
// 지형이면 비어 있다. 오류: actor를 읽지 못함.
Result<Optional<VolumeTerrain>> FindVolumeTerrain(World& world, ObjectHandle actor) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
