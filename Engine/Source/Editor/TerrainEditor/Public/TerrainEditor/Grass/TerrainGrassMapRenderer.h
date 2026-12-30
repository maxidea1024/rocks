#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <TerrainEditor/Grass/TerrainGrassMapRequest.h>
#include <TerrainEditor/Grass/TerrainGrassMapResult.h>

namespace rocks {

class World;

// 지형 머티리얼을 component의 정점마다 그려 grass weight와 높이를 읽는 쪽이다(Docs/Design/Terrain
// 6.8.2절 — UE FLandscapeGrassMapsBuilder의 렌더 부분). TerrainGrassBuilder가 언제 무엇을 그릴지
// 정하고 이것에 요청한다.
//
// 구현의 약속: Begin이 준 번호마다 Cancel하지 않는 한 결과가 정확히 하나 나온다. 결과는 Begin을
// 부른 때의 지형 데이터와 머티리얼로 그린 것이다. 렌더러가 그 데이터를 아직 받지 않았거나 이미 다음
// 것으로 바꿨으면 결과의 error가 NotReady다.
//
// 스레드: World의 게임 스레드에서만 부른다.
class TerrainGrassMapRenderer {
public:
    virtual ~TerrainGrassMapRenderer() = default;

    // world를 그릴 수 있는지다(렌더 연결이 있는지). 거짓이면 TerrainGrassBuilder는 낡은 map을
    // 그대로 둔다.
    virtual bool IsAvailable(const World& world) const noexcept = 0;

    // 아직 읽거나 컴파일하는 것(셰이더, 텍스처, 저장한 머티리얼의 새 내용)의 수다. 0이 아닌 동안의
    // NotReady는 Wait를 되풀이하면 풀릴 일이라 TerrainGrassBuilder가 다시 시도한 수에 넣지 않는다.
    // 수가 바뀌면 읽기가 나아가는 것이다. 오래 바뀌지 않으면 TerrainGrassBuilder가 그만둔다.
    virtual uint64 LoadingCount(const World& world) const noexcept = 0;

    // Wait를 되풀이해도 지금은 그릴 수 없는가다: 저장한 머티리얼의 새 내용이 에디터의 다음 프레임에
    // 전해진다. 참이면 TerrainGrassBuilder는 기다리지 않고 다음 Tick으로 미룬다.
    virtual bool IsPostponed(const World& world) const noexcept = 0;

    // 그리기를 시작하고 0이 아닌 번호를 준다.
    //
    // 오류: 지금은 그릴 수 없는 component면 NotFound(숨긴 지형 — 나중에 다시 묻는다). 셰이더나
    // 텍스처를 기다리는 것은 오류가 아니다: 번호를 주고 결과의 error에 NotReady를 둔다. 그 밖의
    // 오류는 그 component의 실패다.
    virtual Result<uint64> Begin(World& world, const TerrainGrassMapRequest& request) noexcept = 0;

    // 요청을 버린다. 그 결과는 나오지 않는다. 모르는 번호면 아무것도 하지 않는다.
    virtual void Cancel(uint64 ticket) noexcept = 0;

    // world의 끝난 결과 하나를 out에 옮기고 참을 준다. 없으면 거짓이다. 막지 않는다.
    virtual bool Take(World& world, TerrainGrassMapResult& out) noexcept = 0;

    // 이 스레드에서 렌더를 한 걸음 진행한다(저장 직전과 명령줄). 텍스처와 셰이더를 기다리는 일도
    // 진행한다. 끝난 결과 없이 돌아올 수 있다: 오래 걸리는 컴파일 중에도 사람이 취소할 수 있어야
    // 한다. world에 시작한 요청이 없으면 바로 돌아온다.
    virtual void Wait(World& world) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
