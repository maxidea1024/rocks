#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러가 그려서 readback하는 요청 하나가 어디까지 갔는지다(ReadbackRequestQueue).
enum class ReadbackRequestState : uint8 {
    // 다음 packet을 기다린다.
    Waiting,
    // 만드는 중인 packet에 실었다(Commit 전).
    Loaded,
    // 렌더러가 받았다. 결과 통지를 기다린다.
    Sent,
    // 결과가 있다. Take를 기다린다.
    Finished
};

} // namespace rocks
