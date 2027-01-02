#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Animation/Composition/BlendEasing.h>
#include <AnimationRuntime/Composition/AnimationCompositionBlendPhase.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 재생 하나의 지금 상태다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionPlayStatus {
    AssetId asset;
    Name section;
    // 타임라인 위치(초)다.
    float position = 0.0f;
    // 재생할 때나 SetPlayRate로 준 배율이다. 에셋의 rateScale은 들어 있지 않다.
    float playRate = 1.0f;
    bool paused = false;
    // 이어질 섹션이 없는 끝에 닿아 머물러 있다.
    bool reachedEnd = false;
    // 끝에서 스스로 블렌드 아웃하는지다(재생할 때 덮어쓴 값, 없으면 에셋 값).
    bool autoBlendOut = true;
    // 시간을 따르는 재생이다(6.12절). 없으면 null이다.
    AnimationCompositionHandle leader;
    float weight = 0.0f;

    // 아래는 마지막으로 시작한 블렌드다. AnimationCompositionPlayResume으로 옮기면 같은 가중이
    // 나온다.
    AnimationCompositionBlendPhase phase = AnimationCompositionBlendPhase::In;
    float blendFrom = 0.0f;
    float blendTime = 0.0f;
    double blendElapsed = 0.0;
    BlendEasing blendEasing = BlendEasing::Hermite;
    Name blendBoneProfile;
};

} // namespace rocks
