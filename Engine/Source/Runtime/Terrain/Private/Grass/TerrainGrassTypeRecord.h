#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <World/SceneComponent.h>

#include "TerrainGrassTypeState.h"
#include "TerrainGrassTypeValues.h"

namespace rocks {

// World가 쓰는 grass 종류 하나다.
struct TerrainGrassTypeRecord {
    // variety마다 실행 중에 알게 된 것이다.
    struct Variety {
        // 메시의 bounds다. 그 메시를 쓰는 컴포넌트가 메시를 읽은 뒤에 안다. 작업이 인스턴스의
        // 경계를 미리 구하는 데만 쓴다(없으면 게임 스레드가 구한다).
        Optional<ComponentBounds> meshBounds;
        // 밀도를 낮췄다고 이미 알렸다.
        bool densityWarned = false;
    };

    AssetId id;
    // ComponentAssetLoader에 요청한 자리 번호다.
    uint32 slot = 0;
    TerrainGrassTypeState state = TerrainGrassTypeState::Loading;
    // 에디터가 넣은 값이다(TerrainGrassSystem::UpdateType). 늦게 온 에셋으로 덮지 않는다.
    bool edited = false;
    // Ready일 때 값이 있다.
    SharedPtr<const TerrainGrassTypeValues> values;
    Array<Variety> varieties{TerrainAllocator()};
};

} // namespace rocks
