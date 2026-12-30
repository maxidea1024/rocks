#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 포트 함수 판 올림이 알리는 핀 이름 바꿈 하나다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절). 입력·출력 이름 모두다(출력은 노드 key가 아니라 서명
// 이름 — 같은 이름 입력이 있어 "#Out" key인 출력도 서명 이름으로 적는다). 수명: 갱신 함수가 돌려준
// 문자열은 호출 동안 살아 있어야 한다(보통 정적 문자열).
struct PlumePortPinRename {
    StringView from;
    StringView to;
};

} // namespace rocks
