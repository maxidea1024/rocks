#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::net {

// 레벨에 놓인 객체가 저장된 그대로가 아니어서 상태를 보내야 하는 까닭이다(Docs/Design/
// GameNetworking 6.55절). 진단만 본다. None이 아니면 보내는 것은 모두 같다.
enum class NetTouch : uint8 {
    None,      // 손대지 않았다. 아무 연결에도 레코드가 가지 않는다
    NotJudged, // 견주지 않았다
    Late,      // 명단과 함께 등록한 것이 아니다
    Saved,     // 저장 기록에서 되살렸다
    Value,     // 복제 필드의 값이 다르거나 견줄 수 없다
    Place,     // 자리, 붙은 부모, 속도
    Component, // component의 켜짐·보임·복제 표지
    Structure, // 부분을 더하거나 뺐다
    Owner,     // 소유 연결이나 조종 연결이 있다
    Linked,    // 다른 레벨을 가리키는 저장된 참조를 채웠다
    Group,     // 그룹, 필터, 필드의 문
    Memory,    // 담아 둘 메모리가 없었다
    Disabled,  // net.repl.skip_untouched가 꺼져 있다
    Resent,    // 전체를 다시 보내기로 했다
    Rpc,       // 이 객체의 RPC를 불렀다
};

// 진단에 쓰는 영어 구절이다.
ROCKS_NETREPLICATION_API StringView NetTouchText(NetTouch touch) noexcept;

} // namespace rocks::net
