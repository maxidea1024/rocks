#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// AnimationGraphLive::Take가 방금 본 그래프다(Docs/Design/AnimationGraph 28.3절). 화면에 보이는
// 것(Shown)은 한 프레임 앞의 것이라 새 판을 적용한 바로 뒤에는 이것과 다르다. names는 캐릭터의
// 것이므로 Take를 부른 자리에서만 쓴다.
struct AnimationGraphLiveTaken {
    // 도는 그래프가 있는지다. 거짓이면 나머지는 비어 있다.
    bool isRunning = false;
    // 도는 그래프의 경로다(AnimationTracedGraph::path).
    Name path{};
    ContentHash program{};
    // 도는 프로그램의 이름 pool이다.
    NamePool* names = nullptr;
};

} // namespace rocks::editor
