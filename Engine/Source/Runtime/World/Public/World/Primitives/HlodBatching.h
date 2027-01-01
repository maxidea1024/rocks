#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// HLOD 층이 무엇이든 이 Component를 따로 만드는 방법이다(UE EHLODBatchingPolicy — Docs/Design/Hlod
// 2.3절). 감싸는 층에서도 등대처럼 모양이 중요한 것을 남길 때 쓴다.
ROCKS_ENUM()
enum class HlodBatching : uint8 {
    // 층의 방법을 따른다.
    None = 0,
    // 메시의 낮은 LOD를 인스턴스로 그린다.
    Instances = 1,
    // 다른 메시와 합치되 머티리얼을 굽지 않는다.
    MeshSections = 2
};

} // namespace rocks
