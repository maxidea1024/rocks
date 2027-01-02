#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

class EditorPackageSet;
class World;

// 소스 변환이 쓰는 것이다. 모두 부르는 동안만 빌린다.
struct HlodSourceContext {
    Allocator& allocator;
    // 저장된 레벨을 연 편집 World다. 읽기만 한다.
    World& world;
    // 메시와 머티리얼을 여는 자리다.
    EditorPackageSet& packages;
};

} // namespace rocks
