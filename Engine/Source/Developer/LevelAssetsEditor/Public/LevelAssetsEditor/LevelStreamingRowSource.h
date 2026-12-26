#pragma once

#include <Base/Types.h>

namespace rocks {

// 레벨을 셀로 나눌 때 쓰는 스트리밍 행(StreamingActorDescriptor — Actor마다의 bounds, 격자, 층)을
// 어디서 얻는지다(Docs/Design/Ignis 14.17.3절).
enum class LevelStreamingRowSource : uint8 {
    // 편집 World의 지금 상태로 만든다. 저장하지 않은 편집도 보인다. 메시 컴포넌트의 bounds는 메시를
    // 읽은 뒤에만 맞으므로, 에셋을 읽는 World(에디터)에 쓴다.
    World,
    // 레벨 에셋에 저장된 행이다. 쿠킹도 이 행을 쓰므로 셀이 쿠킹과 같다. 연 레벨을 고치지 않는
    // 도구(bake-lighting 명령)에 쓴다. 저장한 뒤 옮긴 Actor는 옛 자리로 센다. 저장본이 스트리밍하지
    // 않으면 World에서 켰더라도 셀이 없다.
    SavedLevel
};

} // namespace rocks
