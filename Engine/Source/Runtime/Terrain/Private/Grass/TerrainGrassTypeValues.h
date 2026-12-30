#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassVarietyValues.h"

namespace rocks {

class TerrainGrassType;

// grass 종류 에셋의 값을 옮긴 것이다. 에셋 객체는 다른 Registry에 있고 내려갈 수 있으므로 grass
// 시스템은 이 사본만 읽는다. 만든 뒤 바뀌지 않는다.
struct TerrainGrassTypeValues {
    // TerrainGrassType::StateHash다. 같으면 같은 인스턴스가 나온다.
    ContentHash state;
    bool enableDensityScaling = true;
    Array<TerrainGrassVarietyValues> varieties{TerrainAllocator()};

    // 오류: 범위 밖의 값은 InvalidArgument, 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const TerrainGrassTypeValues>>
    TryCopy(const TerrainGrassType& type) noexcept;
};

} // namespace rocks
