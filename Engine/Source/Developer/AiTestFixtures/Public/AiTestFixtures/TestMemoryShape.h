#pragma once

#include <Base/Types.h>

namespace rocks::ai_fixture {

// 시험 실행 노드의 memory 설정과 생존 수 칸이다(에셋 필드 값을 실행 노드로 옮긴다). live가 있으면
// 실행 노드의 생성자·소멸자가 센다(template 만들기 실패가 만든 노드를 모두 소멸하는지 본다 —
// Docs/Design/AiRuntime 3.7절 8).
struct TestMemoryShape {
    uint32 size = 0;
    uint32 alignment = 1;
    int32* live = nullptr;
};

} // namespace rocks::ai_fixture
