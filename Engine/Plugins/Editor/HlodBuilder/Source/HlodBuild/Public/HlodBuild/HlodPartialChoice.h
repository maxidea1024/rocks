#pragma once

namespace rocks {

struct HlodDataValues;
struct HlodJobChoice;

// 일부만 구울 때의 입력이다. 모두 빌린 값이며 호출 동안만 읽는다.
struct HlodPartialChoice {
    const HlodJobChoice& choice;
    // 지금 게시된 결과다(ReadHlodData).
    const HlodDataValues& previous;
};

} // namespace rocks
