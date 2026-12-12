#pragma once

#include <Base/Types.h>
#include <string.h>

namespace rocks::ai_fixture {

// 시험 실행 노드의 memory 설정과 생존 수 칸이다(에셋 필드 값을 실행 노드로 옮긴다). live가 있으면
// 실행 노드의 생성자·소멸자가 센다(template 만들기 실패가 만든 노드를 모두 소멸하는지 본다 —
// Docs/Design/AiRuntime 3.7절 8).
struct TestMemoryShape {
    // memory가 셈 칸(uint32)을 담을 만큼 큰가(시험 노드는 앞 4 byte를 호출 수로 쓴다).
    bool HasCounter() const noexcept {
        return size >= sizeof(uint32);
    }

    uint32 size = 0;
    uint32 alignment = 1;
    int32* live = nullptr;
};

// node memory 앞의 셈 칸을 읽는다(정렬과 무관하게 byte 복사).
inline uint32 ReadTestCounter(const uint8* memory) noexcept {
    uint32 value = 0;
    memcpy(&value, memory, sizeof(value));
    return value;
}

inline void WriteTestCounter(uint8* memory, uint32 value) noexcept {
    memcpy(memory, &value, sizeof(value));
}

} // namespace rocks::ai_fixture
