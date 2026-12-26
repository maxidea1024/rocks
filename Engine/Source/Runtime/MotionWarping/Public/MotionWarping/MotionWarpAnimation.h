#pragma once

#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks {

// 계산이 애니메이션에서 읽는 것이다. 시간은 타임라인 초이고 결과는 메시 컴포넌트의 공간이다.
// 할당하지 않고, 같은 인자에는 같은 값을 준다.
class MotionWarpAnimation {
public:
    // begin에서 end로 재생하는 동안의 root 이동이다. begin > end면 역재생이다.
    virtual Transform3f ExtractMotion(float begin, float end) const noexcept = 0;

    // time에서 root의 변환이다.
    virtual Transform3f RootTransform(float time) const noexcept = 0;

    // time에서 bone의 변환이다. 스켈레톤에 없는 본이면 비어 있다.
    virtual Optional<Transform3f> BoneTransform(Name bone, float time) const noexcept = 0;

    // root 이동이 더는 쓰이지 않는 시간이다. 자동 블렌드 아웃이 시작하는 자리이고, 블렌드 아웃을
    // 끈 컴포지션이면 길이다.
    virtual float MotionEnd() const noexcept = 0;

protected:
    ~MotionWarpAnimation() = default;
};

} // namespace rocks
