#pragma once

#include <Core/Text/StringView.h>

// 교환 시험의 임시 프로젝트 기술자다.
namespace rocks::exchange_test {

// 이 플러그인을 켠 프로젝트다. 켜야 세션에 교환 임포터가 든다(Docs/Design/BuildTargets 3.15절
// BD68). 엔진 폴더에 플러그인이 있어야 열린다.
inline constexpr StringView ExchangeProjectDescriptor =
    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
    "{ \"name\": \"UnrealExchange\", \"enabled\": true } ] }\n";

// 플러그인을 말하지 않는 프로젝트다(이 플러그인은 기본으로 꺼져 있다). 엔진 플러그인이 없는 임시
// 엔진 폴더로 쿠킹할 때와 끈 플러그인의 시험에 쓴다.
inline constexpr StringView PlainProjectDescriptor =
    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\" }\n";

} // namespace rocks::exchange_test
