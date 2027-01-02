#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

struct FoliageSpawnProgress;
struct FoliageSpawnReport;

// FoliageVolumeSpawner가 하는 일을 사람에게 보이는 쪽이다. 편집기는 셸 알림으로, 시험은 적어 두는
// 것으로 한다. 부른 안에서 spawner의 함수를 불러서는 안 된다. 스레드: 게임 스레드 전용이다.
class FoliageSpawnWatcher {
public:
    virtual ~FoliageSpawnWatcher() = default;

    // 시작했거나 진행이 달라졌다.
    virtual void OnSpawnProgress(const FoliageSpawnProgress& progress) noexcept = 0;
    // count그루를 바꾸면 되돌리기 기록이 한도를 넘는다. 사람이 그러겠다고 하면 Continue를, 아니면
    // Cancel을 부른다. 땅이 바뀌면 OnSpawnProgress가 다시 오고 이 물음은 없던 것이 된다.
    virtual void OnSpawnQuestion(usize count) noexcept = 0;
    // 끝났다. 시작한 일마다, 그리고 지우기마다 한 번이다.
    virtual void OnSpawnEnded(const FoliageSpawnReport& report) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
