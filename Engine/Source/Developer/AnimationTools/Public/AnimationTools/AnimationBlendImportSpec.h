#pragma once

#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendEventMode.h>
#include <Animation/Blend/AnimationBlendRateAxis.h>
#include <AnimationTools/BlendImportAnalysis.h>
#include <AnimationTools/BlendImportAxis.h>
#include <AnimationTools/BlendImportBoneSpeed.h>
#include <AnimationTools/BlendImportSample.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

// 애니메이션 블렌드 임포트 명세다(Docs/Design/UnrealExchange 23.5절). 기본값은 AnimationBlend
// 기본값과 같다. span은 ImportAnimationBlend가 끝날 때까지 산다.
//
// 사용 예(임포터 Import 안):
//   BlendImportAxis speed;
//   speed.name = "Speed";
//   speed.max = 600.0f;                               // cm/s
//   const BlendImportSample samples[] = {{walkId, Vec2(150.0f, 0.0f)}, {runId, Vec2(600.0f,
//   0.0f)}}; AnimationBlendImportSpec spec; spec.skeleton = skeletonId; spec.axes = Span<const
//   BlendImportAxis>(&speed, 1); spec.samples = samples; auto output = context.Output({},
//   TypeIdOf<AnimationBlend>()); return ImportAnimationBlend(context, output.Value(), spec);
namespace rocks {

struct AnimationBlendImportSpec {
    // 참조할 스켈레톤이다(필수).
    AssetId skeleton{};
    // 1개나 2개다(AnimationBlendMaxAxes).
    Span<const BlendImportAxis> axes{};
    // 비어 있어도 만든다(검증이 경고로 알린다). 순서를 그대로 옮긴다.
    Span<const BlendImportSample> samples{};
    // 재생 설정이다(AnimationBlend의 같은 이름 필드).
    bool useGrid = false;
    AnimationBlendDiagonal diagonal = AnimationBlendDiagonal::Tangential;
    AnimationBlendRateAxis rateAxis = AnimationBlendRateAxis::None;
    float weightSpeed = 0.0f;
    bool weightEaseInOut = true;
    Span<const BlendImportBoneSpeed> boneWeightSpeeds{};
    // 스켈레톤의 본별 블렌드 프로필 이름이다(없으면 비운다). boneWeightSpeeds와 함께 쓰지 않는다.
    StringView boneProfile{};
    float boneProfileSpeed = 0.0f;
    bool meshSpaceBoneBlend = false;
    bool loop = true;
    bool markerSync = true;
    bool matchMarkerPhases = false;
    AnimationBlendEventMode eventMode = AnimationBlendEventMode::HighestWeight;
    // 편집기 전용 값이다(편집기 데이터가 없는 빌드는 버린다). 두 에셋은 열지 않고 약하게 가리킨다.
    // 비어 있어도 된다. analysis는 앞에서부터 축마다 하나이고 축보다 적어도 된다.
    AssetId previewMesh{};
    AssetId previewBaseClip{};
    Span<const BlendImportAnalysis> analysis{};
    // 재임포트에서도 재생 설정, 편집기 전용 값, 축의 완화 설정을 명세 값으로 바꾼다. 거짓이면
    // 보존한다.
    bool replaceSettingsOnReimport = false;
};

} // namespace rocks
