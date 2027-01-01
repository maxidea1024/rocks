#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/WorldLayerType.h>
#include <World/Streaming/StreamingGrid.h>
#include <WorldStreaming/StreamingCellInfo.h>

namespace rocks {

// 한 맵의 스트리밍 셀 표와 셀 준비를 주는 쪽이다(Docs/Design/WorldStreaming 4.1.1절).
// WorldStreamingSubsystem은 셀을 이 창으로만 읽는다. 셀 번호는 MakeCells가 준 표의 원소 번호다.
//
// 모든 함수는 World의 게임 스레드에서, World::CanAdoptLevelNow()인 자리에서 불린다. 소멸하면 걸린
// 준비를 모두 거둔다. World를 파괴하기 전에 없앤다.
class StreamingCellSource {
public:
    virtual ~StreamingCellSource() = default;

    // 셀 표를 만든다. 스트리밍을 시작할 때 한 번 불린다.
    virtual Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept = 0;

    // WorldStreamingSettings::layers와 같은 순서의 층 종류를 만든다. MakeCells 다음에 한 번 불린다.
    virtual Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept = 0;

    // HLOD 셀의 격자를 만든다(Docs/Design/Hlod 5.3절). 셀의 격자 번호는 설정의 격자 수부터 이 표의
    // 순서다. MakeCells 다음에 한 번 불린다. HLOD 셀이 없는 공급자는 재정의하지 않는다.
    virtual Result<Array<StreamingGrid>> MakeHlodGrids(Allocator& allocator) noexcept {
        return Result<Array<StreamingGrid>>::Success(Array<StreamingGrid>(allocator));
    }

    // 디버그 그리기가 쓰는 층의 색이다(WorldStreamingSettings::layers 번호). 층 색은 편집 데이터라
    // 쿠킹한 맵에는 없다. 없으면 값이 없다.
    virtual Optional<Color> DebugLayerColor(uint16 layer) const noexcept {
        (void)layer;
        return Optional<Color>();
    }

    // cell의 준비를 건다. 부르는 쪽은 결과를 받거나 거둘 때까지 같은 셀을 다시 걸지 않는다.
    // 우선순위가 같으면 건 순서대로 준비한다. 오류면 준비는 걸리지 않았다.
    virtual Result<void> StartPrepare(uint32 cell, LoadPriority priority) noexcept = 0;

    // 걸린 준비의 우선순위를 바꾼다. 걸리지 않은 셀이면 아무것도 하지 않는다.
    virtual void SetPreparePriority(uint32 cell, LoadPriority priority) noexcept = 0;

    // 걸린 준비를 거두고, 끝났지만 아직 받지 않은 결과도 놓는다.
    virtual void CancelPrepare(uint32 cell) noexcept = 0;

    // cell의 준비가 끝났으면 결과를 out에 옮기고 참이다. 아직이면 거짓이고 out은 그대로다. 성공한
    // 결과의 PreparedLevel::StreamingCell()은 cell이어야 한다.
    virtual bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept = 0;

    // 걸린 cell 준비를 호출 스레드에서 끝낸다. 성공하면 TakePrepared가 결과(실패한 준비 포함)를
    // 준다. World Tick 밖에서 불린다. 프레임 안의 동기 로드가 필요하면 공급자가
    // EngineBlockingSection을 연다. 수명 hook을 부르는 일을 하지 않는다. 오류면 지금 기다릴 수 없는
    // 것이고 준비는 그대로 걸려 있다.
    virtual Result<void> FinishPrepare(uint32 cell) noexcept = 0;

    // 앞으로 프레임마다 게임 스레드에서 셀을 준비하는 데 쓸 시간이다. 0이면 한도가 없다.
    virtual void SetPrepareBudget(uint64 nanoseconds) noexcept = 0;

    // 마지막 진행이 게임 스레드에서 셀을 준비하는 데 쓴 시간이다.
    virtual uint64 LastPrepareNanoseconds() const noexcept = 0;
};

} // namespace rocks
