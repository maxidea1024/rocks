#pragma once

#include <Base/Types.h>

namespace rocks {

// 프로그램 하나의 표가 가질 수 있는 가장 큰 크기다. 로드할 때 넘으면 CorruptData다.
struct RigProgramLimits {
    static constexpr uint32 Instructions = 262144;
    static constexpr uint32 Operands = 1048576;
    static constexpr uint32 Constants = 262144;
    static constexpr uint32 Numbers = 4194304;
    static constexpr uint32 Names = 65536;
    static constexpr uint32 Works = 262144;
    static constexpr uint32 Variables = 4096;
    static constexpr uint32 Nodes = 65536;
    static constexpr uint32 Copies = 262144;
    static constexpr uint32 Jumps = 65536;
    static constexpr uint32 Loops = 65536;
    static constexpr uint32 Events = 1024;
    // 겹친 반복의 깊이와, 이벤트가 이벤트를 부르는 깊이다.
    static constexpr uint32 LoopDepth = 16;
    static constexpr uint32 EventDepth = 16;
};

} // namespace rocks
