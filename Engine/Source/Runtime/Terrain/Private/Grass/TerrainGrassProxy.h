#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassTypeBinding.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// grass가 있는 지형 Actor(주인이나 region) 하나다.
struct TerrainGrassProxy {
    // grass 컴포넌트를 담는 TerrainGrassActor다. 처음 놓을 때 만든다. 새로 만들 때마다 serial이
    // 바뀐다.
    ObjectHandle actor;
    uint64 actorSerial = 0;
    // Actor에 넣은 위치와 이동성, 숨김이다.
    Transform placed;
    bool movable = false;
    bool hidden = false;

    // 지형 Actor에서 읽은 값이다. overridesSerial은 재정의가 바뀔 때마다 새 번호다.
    Array<TerrainGrassTypeBinding> overrides{TerrainAllocator()};
    uint64 overridesSerial = 0;
    bool holdout = false;

    // 위 값을 한 번이라도 읽었다. 그 뒤로는 읽지 못해도 앞의 값을 쓴다.
    bool isRead = false;
    // 마지막으로 본 Tick에 읽지 못한 까닭이다.
    ErrorCode readError = ErrorCode::None;
    // 마지막으로 본 Tick이다.
    uint64 visited = 0;
};

} // namespace rocks
