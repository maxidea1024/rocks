#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseBlendProfile.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AnimationRuntime/PoseSocket.h>
#include <AnimationRuntime/PoseVirtualBone.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

class SkeletalMesh;
class PoseSkeleton;

// mesh와 skeleton의 연결을 out에 만든다(Docs/Design/AnimationRuntime 3.3절).
//
// 차례: 호환 판정(MergeBoneHierarchy — UE IsCompatibleMesh 부모 사슬 검사), 메시 본(기준 pose는
// float로 반올림), 가상 본(원본·대상 둘 다 있을 때 — 부모 = 원본, 기준 local = 대상 component를
// 원본 component 기준으로), 기준 component pose(MultiplyDiscardShear), 대응 표, 리타깃 방식, 소켓
// 표, 본별 블렌드 프로필. report.warnings는 시작할 때 비우고, 버린 가상 본과 본 없는 소켓을
// 더한다(UE는 말없이 건너뛴다).
//
// 전제: mesh·skeleton은 로드 검증(ValidateSkeletalMesh·ValidateSkeleton)을 통과했고 Name은 같은
// pool이 발급했다. 에셋 객체는 그 Registry 소유 스레드에서 읽는다.
//
// 오류: 호환 판정 실패는 MergeBoneHierarchy의 진단(SkeletonMismatch·InvalidSkeletonData 등)
// 그대로다. 스켈레톤 본이 0개면 SkeletonMismatch·MissingAncestor(index 0)·InvalidArgument다(UE
// IsCompatibleMesh는 일치 본 0개를 거부한다). 메시 본 + 가상 본 수가 MeshMaxBones를 넘으면
// failure->code InvalidSkeletonData, issue TooManyBones, ErrorCode CapacityExceeded다. 할당 실패는
// 진단 코드 없이 그 오류다. 실패하면 out은 그대로다(report에는 그때까지의 경고가 남을 수 있다).
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildPoseSkeleton(const SkeletalMesh& mesh, const Skeleton& skeleton, PoseSkeleton& out,
                  PoseSkeletonReport& report, SkeletonDiagnostic* failure = nullptr) noexcept;

// 메시 없이 skeleton만으로 연결을 만든다(3.3절, UE FBoneContainer를 USkeleton으로 초기화한 것).
// 스켈레톤의 본이 메시의 본을 대신하므로 본 번호가 스켈레톤 본 번호와 같고 메시 소켓은 없다. 메시를
// 고르지 않은 편집기 계산이 쓴다. 차례, 전제, 오류는 위와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildPoseSkeleton(const Skeleton& skeleton, PoseSkeleton& out, PoseSkeletonReport& report,
                  SkeletonDiagnostic* failure = nullptr) noexcept;

// 스킨 메시 하나와 그 스켈레톤의 연결이다(Docs/Design/AnimationRuntime 3.3절, UE 최종
// FReferenceSkeleton + FSkeletonToMeshLinkup). 본 표는 메시 본(번호 그대로)에 가상 본을 이은
// 것이고, pose 배열의 번호가 이 본 번호다. 부모 번호는 늘 자식보다 작다.
//
// BuildPoseSkeleton으로 만들고 그 뒤에는 바꾸지 않는다. 같은 메시·스켈레톤을 쓰는 컴포넌트가 하나를
// 같이 쓴다.
//
// 사용 예:
//   PoseSkeleton bones(allocator);
//   PoseSkeletonReport report(allocator);
//   SkeletonDiagnostic failure;
//   if (auto built = BuildPoseSkeleton(mesh, skeleton, bones, report, &failure); !built) {
//       Log::Error(...);   // failure.issue·index
//   }
//   for (const PoseSkeletonWarning& warning : report.warnings) {
//       Log::Warning(...); // PoseSkeletonWarningName(warning.kind)
//   }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API PoseSkeleton {
public:
    explicit PoseSkeleton(Allocator& allocator) noexcept;
    PoseSkeleton(PoseSkeleton&&) noexcept = default;
    PoseSkeleton& operator=(PoseSkeleton&&) noexcept = default;

    // 본 수(메시 본 + 가상 본)다.
    uint32 BoneCount() const noexcept {
        return static_cast<uint32>(names_.Size());
    }

    // 메시 본 수다. 가상 본은 그 뒤 번호다.
    uint32 RawBoneCount() const noexcept {
        return rawBoneCount_;
    }

    // 부모 번호다(루트는 −1). bone은 BoneCount() 미만이어야 한다.
    int32 ParentIndex(uint32 bone) const noexcept {
        return parents_[bone];
    }

    Name BoneName(uint32 bone) const noexcept {
        return names_[bone];
    }

    // 이름의 본 번호다(가상 본 포함, 없으면 −1). O(본 수).
    int32 FindBone(Name name) const noexcept;

    // 기준 pose(local·component — 본 수 길이)다.
    Span<const Transform3f> ReferenceLocal() const noexcept {
        return referenceLocal_.View();
    }

    Span<const Transform3f> ReferenceComponent() const noexcept {
        return referenceComponent_.View();
    }

    // 스켈레톤 기준 local(본 수 길이)이다: 스켈레톤에 대응하는 메시 본은 스켈레톤 기준 pose,
    // 스켈레톤에 없는 메시 본은 메시 기준 local이다. 가상 본은 이 값들로 다시 계산한다. additive
    // 클립 평가의 기준이다(7.6.3절 — UE 쿠킹은 스켈레톤 bone container에서 additive를 bake한다).
    Span<const Transform3f> SkeletonReferenceLocal() const noexcept {
        return skeletonReferenceLocal_.View();
    }

    // 본의 스켈레톤 본 번호다(스켈레톤에 없는 메시 본·가상 본은 −1).
    int32 MeshToSkeleton(uint32 bone) const noexcept {
        return meshToSkeleton_[bone];
    }

    // 스켈레톤 본의 본 번호다(메시에 없으면 −1). skeletonBone은 SkeletonBoneCount() 미만이어야
    // 한다.
    int32 SkeletonToMesh(uint32 skeletonBone) const noexcept {
        return skeletonToMesh_[skeletonBone];
    }

    uint32 SkeletonBoneCount() const noexcept {
        return static_cast<uint32>(skeletonToMesh_.Size());
    }

    // 본의 이동 리타깃 방식이다(대응이 없거나 가상 본이면 Animation).
    BoneTranslationRetarget RetargetMode(uint32 bone) const noexcept {
        return retargetModes_[bone];
    }

    // 소켓 표(메시 소켓, 이어서 메시에 없는 스켈레톤 소켓)다.
    Span<const PoseSocket> Sockets() const noexcept {
        return sockets_.View();
    }

    // 이름의 소켓 표 번호다(없으면 −1). O(소켓 수).
    int32 FindSocket(Name name) const noexcept;

    // 이름의 본별 블렌드 프로필이다. 없거나(빈 이름 포함) BlendMask 방식이면 null이다. 수명은 이
    // 객체와 같다. O(프로필 수).
    const PoseBlendProfile* FindBlendProfile(Name name) const noexcept;

    // 가상 본 목록(본 번호 오름차순 — RawBoneCount()부터 끝까지)이다.
    Span<const PoseVirtualBone> VirtualBones() const noexcept {
        return virtualBones_.View();
    }

private:
    friend ROCKS_ANIMATIONRUNTIME_API Result<void>
    BuildPoseSkeleton(const SkeletalMesh& mesh, const Skeleton& skeleton, PoseSkeleton& out,
                      PoseSkeletonReport& report, SkeletonDiagnostic* failure) noexcept;
    friend ROCKS_ANIMATIONRUNTIME_API Result<void>
    BuildPoseSkeleton(const Skeleton& skeleton, PoseSkeleton& out, PoseSkeletonReport& report,
                      SkeletonDiagnostic* failure) noexcept;

    // 메시의 본과 소켓을 받아 만든다. 위 두 함수가 부른다.
    static Result<void> Build(const BoneHierarchy& meshBones, Span<const BoneSocket> meshSockets,
                              const Skeleton& skeleton, PoseSkeleton& out,
                              PoseSkeletonReport& report, SkeletonDiagnostic* failure) noexcept;

    // 가상 본의 skeletonReferenceLocal_을 스켈레톤 기준 자세의 원본→대상으로 바꾼다.
    Result<void> PlaceVirtualBonesOnSkeleton() noexcept;

    Array<Name> names_;
    Array<int32> parents_;
    Array<Transform3f> referenceLocal_;
    Array<Transform3f> referenceComponent_;
    Array<Transform3f> skeletonReferenceLocal_;
    Array<int32> meshToSkeleton_;
    Array<int32> skeletonToMesh_;
    Array<BoneTranslationRetarget> retargetModes_;
    Array<PoseSocket> sockets_;
    Array<PoseVirtualBone> virtualBones_;
    Array<PoseBlendProfile> blendProfiles_;
    uint32 rawBoneCount_ = 0;
};

} // namespace rocks
