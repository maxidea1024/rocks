#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 배치의 구역 하나다(Docs/Design/Terrain 6.8.4절). 인스턴스 컴포넌트가 많아야 하나 있다.
struct TerrainGrassSection {
    // 놓은 인스턴스가 없으면 null이다(놓을 것이 없는 구역도 null이다).
    ObjectHandle component;
    // 놓은 배치의 판과 그때의 제외 상자다. 판이 0이면 아직 놓지 않았다.
    uint64 placedRevision = 0;
    uint64 placedBoxes = 0;
    // 지금 이 구역에 닿는 제외 상자의 해시다(닿는 것이 없으면 0). 상자 목록의 번호가 boxesSerial일
    // 때 구했다.
    uint64 boxes = 0;
    uint64 boxesSerial = 0;
    // 도는 작업의 번호와 그 입력이다. 작업이 없으면 job이 0이다. 입력이 그새 바뀌어도 끝까지 돌리고
    // 결과를 넣은 뒤 다시 놓는다: 입력이 프레임마다 바뀌어도(움직이는 제외 상자) 뒤따라간다.
    uint64 job = 0;
    uint64 jobRevision = 0;
    uint64 jobBoxes = 0;
    // 마지막으로 놓다가 실패한 까닭이다. 성공하면 None이 된다.
    ErrorCode error = ErrorCode::None;
    // 이번 Tick에 작업을 시작하지 못한 까닭이다. Tick마다 새로 정한다: 다시 시작할 수 있게 되면
    // 차례를 기다리는 구역도 오류가 아니다.
    ErrorCode startError = ErrorCode::None;
    // 마지막으로 유지 거리 안에 있던 때다.
    double lastNearTime = 0.0;
    uint64 lastNearFrame = 0;

    // 나뉜 뒤로 한 번이라도 놓았다. 입력이 바뀌어 다시 놓는 중이어도 앞의 것이 보인다.
    bool WasPlaced() const noexcept {
        return placedRevision != 0;
    }

    bool IsPlaced(uint64 revision) const noexcept {
        return placedRevision == revision && placedBoxes == boxes;
    }
};

} // namespace rocks
