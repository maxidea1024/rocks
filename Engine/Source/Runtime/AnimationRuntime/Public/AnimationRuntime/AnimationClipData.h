#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/AnimationDiagnostic.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks {

class Package;

// 클립 객체 하나의 재생용 사본이다. 에셋 객체를 쥐지 않으므로 어느 스레드에서나 읽을 수 있다. 단일
// 클립 재생(Docs/Design/EngineRuntime 38.10절)과 애니메이션
// 컴포지션(Docs/Design/AnimationComposition 4.5절)이 함께 쓴다. ReadAnimationClipData로 만들고 그
// 뒤 바꾸지 않는다.
//
// 수명: 할당기는 이 값과, 평가한 속성의 글이 남은 pose보다 오래 살아야 한다. 스레드: 만든 뒤에는
// 여러 스레드가 동시에 읽어도 된다. 이벤트의 설정은 자기 타입의 등록을 붙잡으므로 이 값은 그
// TypeRegistry보다 먼저 사라져야 한다.
struct AnimationClipData {
    explicit AnimationClipData(Allocator& allocator) noexcept
        : playback(allocator), events(allocator), syncMarkers(allocator),
          skeletonReference(allocator), retargetSources(allocator) {
    }

    // 푼 재생 데이터다(스켈레톤 대조 통과 — ValidateCookedAnimationClip).
    ClipPlayback playback;
    Array<ClipEvent> events;
    // events에 설정이 있는 것이 있는지다(Docs/Design/AnimationComposition 8.8절).
    bool hasEventSettings = false;
    // 동기 마커다. 시간 순서이고 [0, playLength] 안이다(ValidateAnimationClip).
    Array<ClipSyncMarker> syncMarkers;
    // 재생 길이(초 — UE GetPlayLength)다.
    float playLength = 0.0f;
    float rateScale = 1.0f;
    ClipInterpolation interpolation = ClipInterpolation::Linear;
    RootMotionSettings rootMotion;
    // 가산 설정이다(AdditiveSettings에서 기준 클립 참조를 뺀 것 — 기준 클립은 쓰는 쪽이 찾는다).
    AdditiveType additiveType = AdditiveType::None;
    AdditiveBasePose additiveBasePose = AdditiveBasePose::None;
    int32 additiveBasePoseFrame = 0;
    // 클립 스켈레톤의 대표 에셋 id다(메시 스켈레톤과 대조 — ERD110).
    AssetId skeleton;
    // 스켈레톤 기준 local pose다(binding 입력).
    Array<Transform> skeletonReference;
    // 클립 retargetSource 이름의 리타깃 pose다(스켈레톤에 있으면 하나, 없으면 빈 목록).
    Array<NamedReferencePose> retargetSources;
    Name retargetSource;
};

// clip과 그 skeleton에서 out을 채운다. package는 clip의 outermost Package다(재생 bulk를 읽는다).
//
// 사용 예(로드 통지의 에셋 범위 안):
//   AnimationClipData data(allocator);
//   ClipDiagnostic failure;
//   if (auto read = ReadAnimationClipData(clip, skeleton, package, data, &failure); !read) { ... }
//
// 오류: ValidateCookedAnimationClip의 오류(재생 데이터 손상·스켈레톤 불일치 — CorruptPackage·
// CorruptData)와 할당 실패다. 진단은 앞의 것만 채운다. 실패하면 out 내용은 정하지 않는다(버린다).
// 스레드: 에셋 객체 Registry의 소유 스레드.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationClipData(const AnimationClip& clip, const Skeleton& skeleton, const Package& package,
                      AnimationClipData& out, ClipDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
