#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionHandle.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 재생 상태가 바뀐 종류다. 한 프레임에 여러 개면 값이 작은 것부터 나온다
// (Docs/Design/AnimationComposition 6.7절).
enum class AnimationCompositionNoticeKind : uint8 {
    BlendingOut,
    BlendedIn,
    SectionChanged,
    Ended
};

// 재생기가 내는 통지 하나다. 시작 통지는 Play를 부른 쪽이 낸다.
struct AnimationCompositionNotice {
    AnimationCompositionNoticeKind kind = AnimationCompositionNoticeKind::Ended;
    AnimationCompositionHandle handle;
    AssetId asset;
    // SectionChanged면 들어간 섹션이다. 나머지는 비어 있다.
    Name section;
    // BlendingOut과 Ended에서 끊겼는지다.
    bool interrupted = false;
};

} // namespace rocks
