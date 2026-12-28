#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 렌더 장면을 진행하는 쪽이다(Docs/Design/Terrain 6.8.2절 "그리는 쪽"). TerrainSceneGrassRenderer가
// 요청을 넣은 뒤 이것으로 장면을 돌린다. 셸에서는 TerrainShellSceneDriver가 구현한다.
//
// 스레드: 게임 스레드에서만 부른다.
class TerrainGrassSceneDriver {
public:
    virtual ~TerrainGrassSceneDriver() = default;

    // 장면을 그릴 수 있는가다(렌더 연결이 있고 장치가 살아 있다).
    virtual bool CanRender() const noexcept = 0;

    // 장면이 아직 읽거나 컴파일하는 것(셰이더, 텍스처, 메시, 저장한 에셋의 새 내용)의 수다.
    // Advance를 되풀이하면 0이 된다. 수가 바뀌지 않으면 나아가지 않는 것이다.
    virtual uint64 LoadingCount() const noexcept = 0;

    // 장면이 보이는 에셋이 저장된 내용보다 뒤처지지 않았는가다. 거짓이면 지금 그린 것은 옛
    // 머티리얼의 것일 수 있다.
    virtual bool IsContentCurrent() const noexcept = 0;

    // 프레임 루프 밖에서 장면을 한 걸음 진행하고 그리기가 끝날 때까지 기다린다.
    virtual void Advance() noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
