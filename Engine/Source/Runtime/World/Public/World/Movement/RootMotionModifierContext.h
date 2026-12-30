#pragma once

#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// IRootMotionModifier에 넘기는 이번 이동의 사정이다(Docs/Design/MotionWarping 4.1절).
struct RootMotionModifierContext {
    // 움직임을 준 컴포넌트(IRootMotionProvider)다.
    ObjectHandle provider;
    double deltaSeconds = 0.0;
    // 이동에 곱할 배율이다(Character::RootMotionTranslationScale). 넘기는 움직임에는 아직 곱하지
    // 않았다. 수정자가 이동을 스스로 정한 부분에는 곱하지 않고, 나머지에는 곱한다.
    double translationScale = 1.0;
    // 높이의 방향이다(World, 단위 벡터). 캐릭터는 중력의 반대쪽이다.
    Vec3d up = Vec3d(0.0, 0.0, 1.0);
    // 거짓이면 이 이동은 높이 방향의 움직임을 쓰지 않는다(걷기와 떨어짐).
    bool appliesHeight = true;
};

} // namespace rocks
