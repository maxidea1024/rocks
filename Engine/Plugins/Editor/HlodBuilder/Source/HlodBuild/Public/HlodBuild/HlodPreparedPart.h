#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuildInterface/HlodMeshFacts.h>
#include <HlodBuildInterface/HlodSource.h>
#include <Object/InstancedStruct.h>

namespace rocks {

class HlodBuilder;

// 빌더 하나가 구울 준비가 된 몫이다(HlodPreparedStandIn::parts).
struct HlodPreparedPart {
    explicit HlodPreparedPart(Allocator& allocator) noexcept
        : sources(allocator), meshes(allocator) {
    }

    const HlodBuilder* builder = nullptr;
    Array<HlodSource> sources;
    // 에셋 id 순이다.
    Array<HlodMeshFacts> meshes;
    InstancedStruct<> settings;
};

} // namespace rocks
