#pragma once

#include <Base/Types.h>

namespace rocks {

// 인스턴스 번호 알림의 종류다(UE EInstanceIndexUpdateType — Docs/Design/EngineRuntime 43.5절).
// 물리·천·렌더·내비가 인스턴스 번호로 쥔 상태를 맞추는 데 쓴다.
enum class InstanceIndexUpdateType : uint8 {
    // index 번 인스턴스를 더했다(끝에 붙는다).
    Added,
    // index 번 인스턴스를 지웠다. 뒤따르는 Relocated가 빈 자리를 채운다.
    Removed,
    // oldIndex 번 인스턴스가 index 번으로 옮겨졌다(지우기의 당김·끝 옮김).
    Relocated,
    // 모든 인스턴스를 지웠다. index는 지우기 전 수 − 1이다(0개였으면 −1).
    Cleared,
    // 컴포넌트가 파괴된다. index는 마지막 번호다(0개면 −1). 인스턴스는 지우지 않는다.
    Destroyed,
    // index 번 인스턴스의 변환이 바뀌었다(teleport 칸이 그 호출의 방식 — Rocks 추가).
    TransformChanged,
    // 컴포넌트 월드 변환이 바뀌어 모든 인스턴스의 월드 변환이 바뀌었다(index −1 — Rocks 추가).
    AllTransformsChanged,
    // API 밖에서 인스턴스 필드가 바뀌어 전체를 다시 읽어야 한다(index = 새 수 − 1 — Rocks 추가).
    Reset
};

} // namespace rocks
