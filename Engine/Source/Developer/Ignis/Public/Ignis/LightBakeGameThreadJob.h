#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 굽는 동안 고친 것을 따라가면서 게임 스레드에서 한 일 하나다(LightBakeOutcome::longestJob). 어느
// 일이 편집을 얼마나 멈췄는지 볼 때 쓴다.
struct LightBakeGameThreadJob {
    // 일의 이름이다("ReadMesh" 등). 프로그램이 끝날 때까지 산다. 한 일이 없으면 비어 있다.
    StringView name;
    uint64 nanoseconds = 0;
    // nanoseconds 가운데 에셋 패키지를 여는 데 든 시간이다.
    uint64 openNanoseconds = 0;
};

} // namespace rocks
