#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Terrain/Grass/TerrainGrassHoldState.h>

namespace rocks {

class TerrainGrassHoldList;

// 카메라가 곧 갈 자리의 grass를 미리 심어 두는 핸들이다(Docs/Design/Terrain 6.8.8절).
// TerrainGrassSystem::HoldAround가 만든다. 쥐는 동안 그 자리의 grass를 심고 지우지 않으며,
// 사라지거나 Reset하면 놓는다. 이동만 된다.
//
// 사용 예(컷 앞뒤):
//   // 몇 초 전에 쥔다.
//   auto held = terrains->Grass().HoldAround(nextCamera);
//   if (!held) { return held.Error(); }
//   flowers_ = Move(held.Value());
//
//   // 컷 직전(선택): 아직이면 컷을 미룬다. 미루는 시간의 상한은 게임이 둔다.
//   if (!flowers_.IsSettled() && waited < MaxWait) { return; }
//
//   // 컷 뒤, 새 자리에서 한 프레임 이상 그린 다음 놓는다.
//   flowers_.Reset();
//
// 답은 마지막 Tick에 본 것이다. 숨긴 지형을 보이거나, grass 종류를 고치거나, terrain.grass.flush를
// 부른 뒤에는 Tick이 한 번 지난 다음부터 믿는다. 숨긴 지형의 grass는 심기만 하고 메시는 기다리지
// 않는다.
//
// 약속하지 않는 것: 처음 그리는 조합의 파이프라인 컴파일, 텍스처의 큰 mip, 아직 읽지 않은 region.
// 쥔 grass도 렌더러의 인스턴스 한도(render.gpu_scene.max_instances)를 쓰므로 필요한 구간 직전에
// 쥐고 오래 두지 않는다. 창을 최소화해 그리지 않는 동안에는 메시가 끝나지 않아 Loading으로 남는다.
//
// 스레드: World의 게임 스레드 전용이다. World보다 오래 살아도 된다.
class ROCKS_TERRAIN_API TerrainGrassHold {
public:
    TerrainGrassHold() noexcept;
    ~TerrainGrassHold();

    TerrainGrassHold(TerrainGrassHold&& other) noexcept;
    // 쥐고 있던 것을 놓고 other의 것을 받는다. 자기 자신이면 아무것도 하지 않는다.
    TerrainGrassHold& operator=(TerrainGrassHold&& other) noexcept;

    TerrainGrassHold(const TerrainGrassHold&) = delete;
    TerrainGrassHold& operator=(const TerrainGrassHold&) = delete;

    // 쥔 것이 있는지다(State가 Empty가 아니다).
    bool IsValid() const noexcept;

    TerrainGrassHoldState State() const noexcept;

    // 더 기다릴 것이 없는지다(State가 Loading이 아니다). 기다리는 쪽은 이것을 보고, 기다리는 시간의
    // 상한을 스스로 둔다.
    bool IsSettled() const noexcept;

    // 그 자리의 grass 가운데 빠진 것이 있는 까닭이다. 없으면 None이다. 구역이나 종류 하나의 실패는
    // 나머지를 막지 않으므로 Ready이면서 있을 수 있다. 종류, 메시, 머티리얼을 준비하지 못했으면
    // DependencyFailed이고, 놓지 못했으면 그 오류다. 고쳐지면 없어진다.
    ErrorCode Error() const noexcept;

    // 지금 놓는다. 비어 있으면 아무것도 하지 않는다. grass는 terrain.grass.min_time_to_keep과
    // min_frames_to_keep이 지난 뒤에 사라진다.
    void Reset() noexcept;

private:
    friend class TerrainGrassSystem;

    TerrainGrassHold(const SharedPtr<TerrainGrassHoldList>& list, uint64 id) noexcept;

    // World가 끝나면 비는 목록과, 그 안의 번호다.
    WeakPtr<TerrainGrassHoldList> list_;
    uint64 id_ = 0;
};

} // namespace rocks
