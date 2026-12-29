#pragma once

#include <Animation/BoneBlendProfile.h>
#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// name의 프로필이다(없으면 null). 이름은 대소문자를 무시한다.
ROCKS_SKELETONVIEW_API const BoneBlendProfile*
FindBlendProfile(Span<const BoneBlendProfile> profiles, Name name) noexcept;

// 본이나 가상 본 bone의 값이다. 적지 않은 본은 1이다.
ROCKS_SKELETONVIEW_API float BlendScaleOf(const BoneBlendProfile& profile, Name bone) noexcept;

// 이름의 대소문자까지 모두 같은지다.
ROCKS_SKELETONVIEW_API bool AreSameBlendProfiles(Span<const BoneBlendProfile> left,
                                                 Span<const BoneBlendProfile> right) noexcept;

// to를 from으로 바꾼다. 원소는 to의 allocator를 쓴다. 오류: 할당 실패(to의 내용은 정하지 않는다).
ROCKS_SKELETONVIEW_API Result<void> CopyBlendProfiles(Span<const BoneBlendProfile> from,
                                                      Array<BoneBlendProfile>& to) noexcept;

// 스켈레톤의 블렌드 프로필을 고치는 작업 사본이다(Docs/Design/MeshEditor 17.9절 MX9e3). 에셋을
// 붙들지 않는다. 소유 스레드 전용이다.
//
// 사용 예:
//   SkeletonBlendProfiles profiles(allocator);
//   ROCKS_RETURN_IF_ERROR(profiles.Read(skeleton));
//   ROCKS_RETURN_IF_ERROR(profiles.Create(fastArm, BoneBlendProfileMode::TimeFactor));
//   ROCKS_RETURN_IF_ERROR(profiles.SetScale(fastArm, arm, 0.5f, true));
//   if (profiles.IsChanged()) { ... profiles.All() ... }
class ROCKS_SKELETONVIEW_API SkeletonBlendProfiles final {
public:
    explicit SkeletonBlendProfiles(Allocator& allocator) noexcept
        : names_(allocator), parents_(allocator), profiles_(allocator) {
    }

    SkeletonBlendProfiles(const SkeletonBlendProfiles&) = delete;
    SkeletonBlendProfiles& operator=(const SkeletonBlendProfiles&) = delete;

    // 앞 내용을 버리고 skeleton의 본·가상 본과 프로필을 읽는다. 오류: 할당 실패(비어 있다).
    Result<void> Read(const Skeleton& skeleton) noexcept;
    void Clear() noexcept;

    Span<const BoneBlendProfile> All() const noexcept {
        return profiles_.View();
    }

    // 빈 프로필을 끝에 더한다. 오류(그대로다): 빈 이름 InvalidArgument, 있는 이름 AlreadyExists,
    // 할당 실패.
    Result<void> Create(Name name, BoneBlendProfileMode mode) noexcept;
    // 대소문자만 다른 이름으로도 바꾼다. 오류(그대로다): 없는 프로필 NotFound, 빈 이름
    // InvalidArgument, 다른 프로필이 쓰는 이름 AlreadyExists.
    Result<void> Rename(Name from, Name to) noexcept;
    // 오류: 없는 프로필 NotFound.
    Result<void> Remove(Name name) noexcept;

    // 본이나 가상 본 bone의 값을 바꾼다. 1이면 적은 것을 뺀다. descendants면 스켈레톤 계층의 모든
    // 자손과 그 본들에서 나온 가상 본도 바꾼다. 오류(그대로다): 없는 프로필이나 본 NotFound,
    // 유한하지 않거나 0보다 작은 값 InvalidArgument, 할당 실패.
    Result<void> SetScale(Name profile, Name bone, float scale, bool descendants) noexcept;

    // Read 뒤에 값이 하나라도 바뀌었는지다.
    bool IsChanged() const noexcept {
        return changed_;
    }

private:
    // 없으면 프로필의 수다.
    usize IndexOf(Name profile) const noexcept;

    // 본 다음에 가상 본이 온다. 가상 본의 부모는 소스 본이다.
    Array<Name> names_;
    Array<int32> parents_;
    Array<BoneBlendProfile> profiles_;
    bool changed_ = false;
};

} // namespace rocks::editor
