#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Curves 탭의 줄 하나다(Docs/Design/AnimationGraph 27.6절).
struct AnimationGraphCurve {
    explicit AnimationGraphCurve(Allocator& allocator) noexcept : text(allocator) {
    }

    // 문서의 pool 것이다.
    Name name{};
    String text;
    // 목록의 행 키다. 창이 사는 동안 이름마다 같다. 0은 쓰지 않는다.
    uint64 key = 0;
    // 스켈레톤이나 메시의 커브 설정이다.
    bool isMorphTarget = false;
    bool isMaterial = false;
    // 덮지 않아도 목록에 있을 커브인지다.
    bool isListed = false;
    // 보이는 것(캐릭터의 결과나 고른 노드의 자세)이 낸 적이 있는지다.
    bool isEmitted = false;
    // 보이는 것이 지금 내는지다. 덮은 것은 세지 않는다.
    bool isActive = false;
    // 이 창에서 값을 정하는지다. 다른 캐릭터를 따라 하는 동안에는 거짓이다.
    bool isOverridden = false;
    float value = 0.0f;
    // 칸을 끄는 범위다. 본 값에 맞춰 넓어진다(UE와 같은 처음 값이다).
    float low = -1.0f;
    float high = 1.0f;
};

} // namespace rocks::editor
