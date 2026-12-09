#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// LodSyncComponent 대상이 LOD 맞추기에 어떻게 참여하는지다(Docs/Design/EngineRuntime 38.12절, UE
// ESyncOption).
ROCKS_ENUM()
enum class LodSyncOption : uint8 {
    // 이 컴포넌트가 원하는 LOD가 묶음 LOD를 정하는 데 참여한다.
    Drive = 0,
    // 정해진 LOD를 따르기만 한다.
    Passive = 1,
    // 참여하지 않는다.
    Disabled = 2,
};

} // namespace rocks
