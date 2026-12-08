#pragma once

#include <Animation/Skeleton.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// ClipBinding 트랙 하나의 연결 값이다(Docs/Design/AnimationRuntime 5.1절 — UE 트랙 쌍과
// FRetargetSourceCachedData의 본별 값). BuildClipBinding이 만들고 EvaluateClipPose가 읽는다.
struct ClipTrackBinding {
    // 트랙이 움직이는 본 번호(PoseSkeleton 본)다. 메시에 없는 스켈레톤 본이면 −1이다.
    int32 bone = -1;
    // 그 본의 이동 리타깃 방식이다.
    BoneTranslationRetarget mode = BoneTranslationRetarget::Animation;
    // 거짓이면 방식 계산을 건너뛴다(Animation·Skeleton, 또는 원본·대상 값이 리타깃을 만들지 않음).
    bool retarget = false;
    // AnimationScaled·OrientAndScale: 이동 길이 비율(|대상| / |원본|)이다.
    float translationScale = 1.0f;
    // AnimationRelative: 원본 회전⁻¹ × 대상 회전이다.
    Quat rotationDelta = Quat::Identity();
    // AnimationRelative: 대상 이동 − 원본 이동이다.
    Vec3 translationDelta = Vec3::Zero();
    // AnimationRelative: 대상 scale · SafeReciprocal(원본 scale)이다.
    Vec3 scaleFactor = Vec3::One();
    // OrientAndScale: 원본 이동 방향을 대상 이동 방향으로 돌리는 회전이다.
    Quat orientRotation = Quat::Identity();
    // OrientAndScale: 원본·대상 기준 이동이다(애니메이션 이동이 원본과 같으면 대상을 쓴다).
    Vec3 sourceTranslation = Vec3::Zero();
    Vec3 targetTranslation = Vec3::Zero();
};

} // namespace rocks
