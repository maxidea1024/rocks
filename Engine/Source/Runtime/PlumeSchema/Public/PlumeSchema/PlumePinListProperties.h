#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 핀 목록만 가진 노드(MapGet·MapSet·MapFor·If·UsageSelect·TargetSelect)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md). 종류마다 inputs·outputs 가운데 표가 정한
// 목록만 읽는다.
ROCKS_STRUCT()
struct PlumePinListProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumePinListProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeGraphPin> inputs;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks
