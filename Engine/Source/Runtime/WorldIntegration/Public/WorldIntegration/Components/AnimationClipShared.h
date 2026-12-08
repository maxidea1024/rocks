#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/AssetId.h>

namespace rocks {

class Package;

// 단일 클립 재생이 읽는 클립 객체 하나의 공유 사본이다(Docs/Design/EngineRuntime 38.10절 CM7e1 —
// 33.5절 공유 값). 로드 통지가 ReadAnimationClipShared로 만들고 그 뒤 바꾸지 않는다. 여러
// SkeletalMeshComponent가 SharedPtr로 나눠 읽는다.
//
// 수명: 할당기(loader = World 할당기)는 이 값보다 오래 산다. 스레드: 만든 뒤 읽기만 한다.
struct AnimationClipShared final : ComponentAssetShared {
    explicit AnimationClipShared(Allocator& allocator) noexcept
        : playback(allocator), events(allocator), skeletonReference(allocator),
          retargetSources(allocator) {
    }

    // 푼 재생 데이터다(스켈레톤 대조 통과 — ValidateCookedAnimationClip).
    ClipPlayback playback;
    Array<ClipEvent> events;
    // 재생 길이(초 — UE GetPlayLength)다.
    float playLength = 0.0f;
    float rateScale = 1.0f;
    ClipInterpolation interpolation = ClipInterpolation::Linear;
    RootMotionSettings rootMotion;
    // 가산 클립이면 참이다(단일 클립은 참조 pose — 38.10절 CM7e1 5).
    bool additive = false;
    // 클립 스켈레톤의 대표 에셋 id다(메시 스켈레톤과 대조 — ERD110).
    AssetId skeleton;
    // 스켈레톤 기준 local pose다(binding 입력).
    Array<Transform> skeletonReference;
    // 클립 retargetSource 이름의 리타깃 pose다(스켈레톤에 있으면 하나, 없으면 빈 목록).
    Array<NamedReferencePose> retargetSources;
    Name retargetSource;
};

// clip과 그 skeleton에서 out을 채운다(38.10절 CM7e1 1). package는 clip의 outermost Package다(재생
// bulk를 읽는다).
//
// 사용 예(로드 통지의 에셋 범위 안):
//   auto made = SharedPtr<AnimationClipShared>::TryMake(allocator, allocator);
//   if (auto read = ReadAnimationClipShared(clip, skeleton, package, *made.Value()); !read) { ... }
//
// 오류: ValidateCookedAnimationClip의 오류(재생 데이터 손상·스켈레톤 불일치 — CorruptPackage·
// CorruptData), 할당 실패. 실패하면 out 내용은 정하지 않는다(버린다).
ROCKS_WORLDINTEGRATION_API Result<void> ReadAnimationClipShared(const AnimationClip& clip,
                                                                const Skeleton& skeleton,
                                                                const Package& package,
                                                                AnimationClipShared& out) noexcept;

} // namespace rocks
