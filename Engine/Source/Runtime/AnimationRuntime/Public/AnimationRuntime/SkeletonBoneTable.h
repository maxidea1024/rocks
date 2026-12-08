#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class Skeleton;
class SkeletonBoneTable;

// skeleton의 최종 본 표(원본 본 + 가상 본)를 out에 만든다(Docs/Design/AnimationRuntime 7.9.2절, UE
// USkeleton의 FReferenceSkeleton). 가상 본은 virtualBones 순서대로 원본·대상 이름을 지금까지의
// 표에서 찾아 둘 다 있을 때만 들어가고 부모는 원본이다.
//
// 결과: 할당 실패면 그 오류이고 out은 그대로다. 스레드: skeleton을 읽기만 한다.
ROCKS_ANIMATIONRUNTIME_API Result<void> BuildSkeletonBoneTable(const Skeleton& skeleton,
                                                               SkeletonBoneTable& out) noexcept;

// 스켈레톤의 최종 본 표다(7.9.2절). 마스크 가중(BoneMask.h)이 이 표 번호로 만들어진다. 원본 본
// 번호는 스켈레톤 본 번호와 같고 가상 본은 RawBoneCount()부터다. 부모 번호는 늘 자식보다 작다.
//
// 사용 예:
//   SkeletonBoneTable table(allocator);
//   if (auto built = BuildSkeletonBoneTable(skeleton, table); !built) { return built; }
//   const int32 spine = table.FindBone(spineName);
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API SkeletonBoneTable {
public:
    explicit SkeletonBoneTable(Allocator& allocator) noexcept
        : names_(allocator), parents_(allocator) {
    }

    SkeletonBoneTable(SkeletonBoneTable&&) noexcept = default;
    SkeletonBoneTable& operator=(SkeletonBoneTable&&) noexcept = default;

    uint32 BoneCount() const noexcept {
        return static_cast<uint32>(names_.Size());
    }

    // 스켈레톤 원본 본 수다. 가상 본은 그 뒤 번호다.
    uint32 RawBoneCount() const noexcept {
        return rawBoneCount_;
    }

    // 부모 번호다(루트는 −1).
    int32 ParentIndex(uint32 bone) const noexcept {
        return parents_[bone];
    }

    Name BoneName(uint32 bone) const noexcept {
        return names_[bone];
    }

    // 앞에서부터 첫 같은 이름(Name 비교)의 번호다. 없으면 −1이다.
    int32 FindBone(Name name) const noexcept;

private:
    friend Result<void> BuildSkeletonBoneTable(const Skeleton& skeleton,
                                               SkeletonBoneTable& out) noexcept;

    Array<Name> names_;
    Array<int32> parents_;
    uint32 rawBoneCount_ = 0;
};

} // namespace rocks
