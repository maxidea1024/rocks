#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <MotionWarping/MotionWarpWindowPhase.h>

namespace rocks {

// 구간 하나의 실행 상태다(Docs/Design/MotionWarping 3.6절). 네트워크 예측은 값으로 복사해 저장하고
// 되감을 때 되돌린다.
struct MotionWarpWindowState {
    MotionWarpWindowPhase phase = MotionWarpWindowPhase::Waiting;
    // phase가 Disabled이고 아직 들어서지 않았다. 들어섰다가 벗어날 때까지 꺼져 있다.
    bool isDisabledAhead = false;
    // 빠르기가 Automatic일 때 오차를 나누는 방법이다(3.3, 3.8절). 참이면 애니메이션의 움직임을
    // 따라, 거짓이면 곡선을 따라 나눈다. 차례로 translationPace, sidewaysPace, rotationPace의
    // 것이다.
    bool followsMotion = false;
    bool followsSideways = false;
    bool followsTurn = false;
    // 이번 조각에서 맞추기 시작하는지다. 계산하는 동안에만 쓴다.
    bool isStarting = false;
    // facing을 구한 적이 있는지다.
    bool hasFacing = false;
    // 맞추기 시작한 자리다(타임라인 초).
    float startedAt = 0.0f;
    // 마지막으로 본 목표의 자리와 방향이다(World).
    Vec3d targetLocation;
    Quatd targetRotation = Quatd::Identity();
    // 마지막으로 구한, 목표를 바라보는 Actor의 World 방향이다.
    Quatd facing = Quatd::Identity();
    // 구간의 끝에서 root에서 본 기준점이다(2.3절의 P). 메시의 scale을 곱하기 전이다.
    Transform3f pointInRoot = Transform3f::Identity();
    // 맞추기 시작할 때 정한 가는 방향이다(World, 수평인 단위 벡터). 이동의 빠르기를 나눌 때 쓴다.
    Vec3d heading;
    // 앞 조각에서 이 구간이 보내려 한 메시의 자리다(World). 실제 자리와의 차이가 밀려난 만큼이다.
    Vec3d expectedLocation;
    // 밀려나서 생겼고 아직 고치지 않은 이동의 오차다(World — 3.8절의 L). 구간의 끝보다 먼저 마치는
    // 빠르기에서만 쓴다.
    Vec3d displaced;
    // 앞 조각이 끝난 자리다(타임라인 초). 재생이 건너뛰었는지를 안다.
    float evaluatedTo = 0.0f;
    // 가는 쪽으로 몸을 돌리는 각이다(3.8절의 h, σ, 라디안). turnedToward만큼 지금 돌아 있다.
    double turnToward = 0.0;
    double turnedToward = 0.0;
    // 회전의 오차 가운데 아직 고치지 않은 비율이다(3.8절의 ρ).
    double rotationLeft = 1.0;
};

} // namespace rocks
