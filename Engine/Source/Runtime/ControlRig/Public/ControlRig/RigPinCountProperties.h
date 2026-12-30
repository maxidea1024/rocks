#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::nodegraph {

class NodePropertyReader;

} // namespace rocks::nodegraph

namespace rocks {

// 핀의 수를 고르는 노드의 속성이다. Sequence의 출력, Select의 값, Make Array의 원소가 쓴다.
ROCKS_STRUCT()
struct RigPinCountProperties {
    ROCKS_GENERATED_BODY()

    // 핀의 수의 상한이다.
    static constexpr int32 MaxCount = 64;
    static constexpr int32 DefaultCount = 2;

    ROCKS_PROPERTY(Edit, Category = "Pins", Min = 1, Max = 64)
    int32 count = DefaultCount;
};

// 속성에서 핀의 수를 읽는다. 1에서 MaxCount까지다. 오류: 범위 밖이거나 수가 아니면
// InvalidArgument.
ROCKS_CONTROLRIG_API Result<uint32>
ReadRigPinCount(nodegraph::NodePropertyReader& properties) noexcept;

} // namespace rocks
