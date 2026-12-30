#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 포트 서술의 표시 문구다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.2절).
// 정적 테이블이라 Text를 담지 않고, 편집기가 Loc(key, source)로 Text를 만든다. 둘 다 비면 문구
// 없음이다. 수명: 서술과 같다(정적 저장소).
struct PlumePortText {
    StringView key;
    // 영어 원문이다.
    StringView source;
};

} // namespace rocks
