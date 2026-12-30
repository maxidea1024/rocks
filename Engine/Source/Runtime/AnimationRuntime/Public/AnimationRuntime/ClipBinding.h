#pragma once

#include <AnimationRuntime/Attributes/ClipAttributeBinding.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/ClipTrackBinding.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class ClipBinding;
class PoseSkeleton;
class Skeleton;
struct ClipPlayback;
struct NamedReferencePose;

// 쿠킹 클립 playback을 연결 bones에 묶은 값을 out에 만든다(Docs/Design/AnimationRuntime 5.1절).
//
// 트랙마다 메시 본 번호·리타깃 방식·방식별 미리 계산 값(리타깃 원본 pose 대 메시 기준 pose)을 두고
// root 트랙(스켈레톤 본 0의 트랙)을 찾는다. 애니메이션 속성은 본의 이름으로 메시 본을 찾는다.
// retargetSource는 클립의 AnimationClip::retargetSource다 (None이면 스켈레톤 기준 pose — UE
// USkeleton::GetRefLocalPoses).
//
// 전제: bones는 skeleton으로 만든 연결이고 playback은 skeleton의 쿠킹 클립(로드 검증 통과)이다.
// Name은 같은 pool이 발급했다.
//
// 사용 예:
//   ClipBinding binding(allocator);
//   ClipBindingReport report(allocator);
//   if (auto built = BuildClipBinding(bones, skeleton, playback, clip.retargetSource, binding,
//                                     report);
//       !built) {
//       ...
//   }
//
// 경고: report.warnings는 시작할 때 비운다. 리타깃 원본 이름이 없으면
// RetargetSourceMissing(스켈레톤 기준 pose로 대체), 원본 pose가 짧으면 그 범위 밖 트랙 본마다
// RetargetPoseMissingBone(리타깃 건너뜀 — UE와 같다)이다.
//
// 오류: 스켈레톤 본 수가 bones.SkeletonBoneCount()와 다르거나, trackToBone과 tracks 길이가
// 다르거나, 트랙의 스켈레톤 본 번호가 범위 밖이면 InvalidArgument다. 할당 실패는 그 오류다.
// 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildClipBinding(const PoseSkeleton& bones, const Skeleton& skeleton, const ClipPlayback& playback,
                 Name retargetSource, ClipBinding& out, ClipBindingReport& report) noexcept;

// 위와 같되 스켈레톤 객체 대신 그 기준 pose(skeletonReference — Skeleton::bones.referencePose)와
// 리타깃 원본 pose 목록(retargetSources — Skeleton::retargetSources 전부 또는 필요한 것만)을
// 받는다. 스켈레톤 객체를 쥐지 않는 소비자(컴포넌트의 클립 공유 사본 — EngineRuntime 38.10절)가
// 쓴다. 스켈레톤 본 수는 skeletonReference 길이다. 경고·오류·out 규칙은 위와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildClipBinding(const PoseSkeleton& bones, Span<const Transform> skeletonReference,
                 Span<const NamedReferencePose> retargetSources, const ClipPlayback& playback,
                 Name retargetSource, ClipBinding& out, ClipBindingReport& report) noexcept;

// 쿠킹 클립 하나와 연결(PoseSkeleton) 하나의 묶음이다(Docs/Design/AnimationRuntime 5.1절, UE 트랙
// 쌍 목록 + FRetargetSourceCachedData). BuildClipBinding으로 만들고 그 뒤에는 바꾸지 않는다.
// EvaluateClipPose가 프레임마다 읽는다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API ClipBinding {
public:
    explicit ClipBinding(Allocator& allocator) noexcept;
    ClipBinding(ClipBinding&&) noexcept = default;
    ClipBinding& operator=(ClipBinding&&) noexcept = default;

    uint32 TrackCount() const noexcept {
        return static_cast<uint32>(tracks_.Size());
    }

    // 트랙 track의 연결 값이다. track은 TrackCount() 미만이어야 한다.
    const ClipTrackBinding& Track(uint32 track) const noexcept {
        return tracks_[track];
    }

    // 스켈레톤 본 0(root)의 트랙 번호다(없으면 −1).
    int32 RootTrack() const noexcept {
        return rootTrack_;
    }

    // 연결의 본 수다(평가 버퍼 길이).
    uint32 BoneCount() const noexcept {
        return boneCount_;
    }

    // 스켈레톤 기준 root 변환(local)이다. root motion이 root 트랙 없는 클립에 쓰고, 역을 component
    // 공간 변환에 쓴다(Docs/Design/AnimationRuntime 6.1절).
    const Transform3f& RootReference() const noexcept {
        return rootReference_;
    }

    // RootReference()의 역이다(UE FTransform::Inverse — scale 성분이 모두 거의 0이면 항등).
    const Transform3f& RootToComponent() const noexcept {
        return rootToComponent_;
    }

    // 본 bone의 AnimationScaled 길이 비(메시 기준 이동 길이 ÷ 리타깃 원본 이동 길이)다. 트랙과
    // 상관없이 스켈레톤에 대응하는 AnimationScaled 본마다 두고, 나머지 본과 원본 길이가 1e-4 이하인
    // 본은 1이다. additive 클립 재생이 차이 이동에 쓴다(7.6.3절 6 — UE 쿠킹 additive는 스켈레톤 본
    // 전부의 트랙을 가진다). bone은 BoneCount() 미만이어야 한다.
    float ScaledTranslationRatio(uint32 bone) const noexcept {
        return scaledTranslationRatios_[bone];
    }

    // 메시에 있는 본의 애니메이션 속성이다. (메시 본, 이름, 타입) 순이다.
    Span<const ClipAttributeBinding> Attributes() const noexcept {
        return attributes_.View();
    }

private:
    friend ROCKS_ANIMATIONRUNTIME_API Result<void>
    BuildClipBinding(const PoseSkeleton& bones, Span<const Transform> skeletonReference,
                     Span<const NamedReferencePose> retargetSources, const ClipPlayback& playback,
                     Name retargetSource, ClipBinding& out, ClipBindingReport& report) noexcept;

    Array<ClipTrackBinding> tracks_;
    Array<float> scaledTranslationRatios_;
    Array<ClipAttributeBinding> attributes_;
    Transform3f rootReference_;
    Transform3f rootToComponent_;
    int32 rootTrack_ = -1;
    uint32 boneCount_ = 0;
};

} // namespace rocks
