#pragma once

#include "Scene.h"
#include "Sequence.h"

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
class AssetLoader;
} // namespace rocks

namespace breakwater {

// 월드가 문짝과 비룡을 소유한다. 게임 스레드에서 월드를 닫기 전까지만 핸들을 해석한다.
// 생성 실패 시 호출자는 부분 생성된 월드를 통째로 종료한다.
class Station {
public:
    rocks::Result<void> Populate(rocks::World& world, const rocks::AssetLoader& loader,
                                 Scene scene) noexcept;

    // 높이 안개는 그대로 두고 체적 산란만 전환한다. 변경은 다음 렌더 장면 갱신에 반영된다.
    rocks::Result<void> ToggleVolumetricFog(rocks::World& world) noexcept;

    // 개방률 0~1을 월드 기준 이동으로 바꾼다. 문짝을 모두 옮겼을 때만 마지막 값을 갱신한다.
    rocks::Result<void> MoveShutters(rocks::World& world, double opening) noexcept;

    rocks::Result<void> FlyDragon(rocks::World& world, double seconds) noexcept;
    Shot DragonView() const noexcept;

private:
    rocks::ObjectHandle dragon_;
    double dragonTime_ = 0;
    Shot dragonView_{};
    rocks::ObjectHandle fog_;
    rocks::ObjectHandle west_[3];
    rocks::ObjectHandle east_[3];
    double applied_ = 0;
};

} // namespace breakwater
