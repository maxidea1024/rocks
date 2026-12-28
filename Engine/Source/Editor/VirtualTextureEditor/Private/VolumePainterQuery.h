#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 볼륨에 그리는 물체를 찾는 조건이다(VolumePainterSearch). 하나라도 달라지면 "없다"는 답은 낡은
// 것이다.
struct VolumePainterQuery {
    AssetId texture;
    // 볼륨의 [0, 1]³ 상자 → 세계다. 배율이 모두 0보다 커야 한다.
    Transform localToWorld;
    // 레벨을 고칠 때마다 달라지는 번호다(EditDocument::Revision).
    uint64 levelRevision = 0;

    bool operator==(const VolumePainterQuery& other) const noexcept {
        return texture == other.texture && levelRevision == other.levelRevision &&
               localToWorld.rotation == other.localToWorld.rotation &&
               localToWorld.translation == other.localToWorld.translation &&
               localToWorld.scale == other.localToWorld.scale;
    }
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
