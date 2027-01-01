#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋 패키지가 바뀐 까닭이다(EditorWorldServices::ChangeCause — Docs/Design/RocksStrata/
// 40-PeerRequests.ko.md 40.19절 2). 에셋을 고친 결과로 레벨도 고치는 서비스가 쓴다. 되돌리기로 온
// 변경에 레벨을 고치면 레벨의 다시 하기 기록이 지워진다.
enum class PackagesChangeCause : uint8 {
    // 닫혔거나, 까닭이 다른 알림이 합쳐졌거나, 모른다.
    Unknown,
    // 사용자나 도구가 고쳤다.
    Edited,
    // 되돌리기, 다시 하기, 취소가 값을 되썼다.
    Restored
};

} // namespace rocks::editor
