#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassPatch.h"

namespace rocks {

// grass가 있는 지형 component 하나다. (terrain, key) 순서로 둔다.
struct TerrainGrassEntry {
    Guid terrain{};
    IntVec2 key;
    ObjectHandle component;
    ObjectHandle proxy;

    // component에서 읽은 입력이다.
    int32 sizeQuads = 0;
    SharedPtr<const TerrainGrassMap> map;
    SharedPtr<const TerrainGrassTypeTable> types;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    // 입력을 읽을 때마다 새 번호다.
    uint64 source = 0;

    // patches를 만든 입력이다. 하나라도 다르면 다시 고친다.
    uint64 patchSource = 0;
    uint64 patchSettings = 0;
    uint64 patchOverrides = 0;
    Vec3d patchScale;
    // patches를 입력에 맞추지 못한 까닭이다. 다음 Tick에 다시 한다.
    ErrorCode refreshError = ErrorCode::None;
    // 읽는 중이거나 읽지 못한 종류가 있다. 그 종류의 거리는 모른다.
    bool hasLoadingType = false;
    bool hasFailedType = false;

    // 구역의 컴포넌트가 든 Actor의 번호와 넣어 둔 holdout이다(TerrainGrassProxy).
    uint64 actorSerial = 0;
    bool holdout = false;

    Array<TerrainGrassPatch> patches{TerrainAllocator()};
    // patches에서 가장 먼 끝 거리(cm)다. 이보다 먼 component는 구역을 보지 않고 지나간다.
    float farthestCull = 0.0f;
    // 놓았거나 놓는 중인 구역이 있을 수 있다. 참이면 멀어도 구역을 본다(지우는 때를 정한다).
    bool active = false;
};

} // namespace rocks
