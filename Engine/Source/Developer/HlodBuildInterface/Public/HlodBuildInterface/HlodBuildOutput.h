#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuildInterface/HlodOutputComponent.h>

namespace rocks {

// 빌더 하나의 결과다(Docs/Design/Hlod 4.1절). 같은 입력이면 차례까지 같아야 한다.
struct HlodBuildOutput {
    explicit HlodBuildOutput(Allocator& allocator) noexcept : components(allocator) {
    }

    Array<HlodOutputComponent> components;
    // 층의 필터가 작다고 뺀 인스턴스의 수다(보고).
    uint64 filteredInstances = 0;
};

} // namespace rocks
