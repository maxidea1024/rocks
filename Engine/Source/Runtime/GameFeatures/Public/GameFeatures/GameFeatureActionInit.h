#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Engine;

// GameFeatureAction::CreateRun이 받는 값이다(Docs/Design/ModularGameplay 6.2절). 가리키는 것은
// CreateRun을 부르는 동안만 유효하다. 다만 allocator와 engine은 실행 객체보다 오래 산다.
struct GameFeatureActionInit {
    // 기능(플러그인) 이름이다.
    StringView feature;
    // 실행 객체와 그 내용의 저장소다.
    Allocator* allocator = nullptr;
    Engine* engine = nullptr;
};

} // namespace rocks
