#pragma once

#include <Base/Guid.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Grass/TerrainGrassPlacement.h>
#include <Terrain/TerrainAllocator.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

namespace rocks {

// 구역 하나의 인스턴스를 놓는 작업이다. 입력을 모두 값으로 가지므로 작업 스레드가 World와 에셋을
// 만지지 않는다. handle이 끝나기 전에는 없애지 않는다. 작업 스레드는 instances와 error만 쓰고,
// 게임 스레드는 끝난 뒤에만 읽는다.
struct TerrainGrassJob {
    // 구역의 job 번호와 견준다. 다르면 그새 필요 없어진 결과다.
    uint64 id = 0;
    // 결과를 넣을 곳이다.
    Guid terrain{};
    IntVec2 key;
    NameKey grass;
    int32 variety = 0;
    int32 section = 0;
    // 제외 상자만 바뀌어 다시 놓는다(TerrainGrassCandidate::refresh).
    bool refresh = false;
    // 쥔 자리의 몫으로 시작했다. 그 사이에 필요한 쪽이 바뀌어도 끝까지 이 몫에 센다.
    bool isHeld = false;

    TerrainGrassPlacement placement;
    Optional<ComponentBounds> meshBounds;

    InstancedStaticMeshInstances instances{TerrainAllocator()};
    ErrorCode error = ErrorCode::None;
    WorkerTaskHandle handle;

    void Run() noexcept;
};

} // namespace rocks
