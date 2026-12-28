#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks {

// 에디터가 틈틈이 만드는 grass map의 배경 작업 표시다(Docs/Design/Terrain 6.8.5절 — UE의
// FLandscapeNotification 자리). 남은 것이 있는 동안 상태 표시줄에 "Building grass maps (3 left)"가
// 보인다. 도중에 일이 늘면 총수도 는다.
//
// 사용 예(매 Tick):
//   progress.Update(builder.PendingCount());
//
// 스레드: 게임 스레드 전용이다. 부서지면 작업을 끝낸다. 진행 허브를 켜지 않은 프로세스에서는
// 아무것도 하지 않는다.
class TerrainGrassProgress final {
public:
    TerrainGrassProgress() noexcept = default;
    ~TerrainGrassProgress();

    TerrainGrassProgress(const TerrainGrassProgress&) = delete;
    TerrainGrassProgress& operator=(const TerrainGrassProgress&) = delete;

    // remaining은 남은 component 수다. 0이면 작업을 끝낸다.
    void Update(usize remaining) noexcept;

private:
    void Begin() noexcept;
    void End() noexcept;

    ProgressTaskHandle task_;
    usize remaining_ = 0;
    // 이 작업이 시작한 뒤 있던 일의 총수다.
    usize total_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
