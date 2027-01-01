#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 닫기 직전 구독자가 불리는 차례다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 1). 앞
// 차례의 구독자가 모두 끝난 뒤 다음 차례가 돈다. 같은 차례 안에서는 등록 순이다.
enum class TransactionClosingOrder : uint8 {
    // 이 Transaction에서 할 일을 마저 쓴다(지형의 병합처럼 스스로 예약한 것).
    Write,
    // 앞 차례가 쓴 결과를 읽고 따라 고친다(움직인 땅 위의 식생처럼). 앞 차례의 구독자는 이것이
    // 고친 것을 보지 못한다.
    Follow
};

} // namespace rocks::editor
