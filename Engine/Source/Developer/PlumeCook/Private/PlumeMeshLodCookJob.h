#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>

namespace rocks {

// Mesh 렌더러 하나의 LOD 값 교환 작업이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.2절). held는 교환 전 편집 값(원소마다 lodLevel·lodBias 차례)이다. compiled는 시스템
// 쿠킹이 실행에 쓰는 판에만 둔다(그 밖은 null — binding 기본값). 수명: compiled는 이 작업보다
// 오래 산다.
struct PlumeMeshLodCookJob {
    explicit PlumeMeshLodCookJob(Allocator& allocator) noexcept
        : emitterName(allocator), held(allocator) {
    }

    ObjectHandle renderer;
    String emitterName;
    const PlumeCompiledSystemData* compiled = nullptr;
    Array<int32> held;
};

} // namespace rocks
