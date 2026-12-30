#pragma once

#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 스켈레톤의 본마다의 translation retargeting 방식을 고치는 작업 사본이다(Docs/Design/MeshEditor
// 17.9절 MX9e2). 에셋을 붙들지 않는다. 소유 스레드 전용이다.
//
// 사용 예:
//   SkeletonRetargeting retargeting(allocator);
//   ROCKS_RETURN_IF_ERROR(retargeting.Read(skeleton));
//   ROCKS_RETURN_IF_ERROR(retargeting.Set(picked, BoneTranslationRetarget::Skeleton, true));
//   if (retargeting.IsChanged()) { ... retargeting.Modes() ... }
class SkeletonRetargeting final {
public:
    explicit SkeletonRetargeting(Allocator& allocator) noexcept
        : names_(allocator), parents_(allocator), modes_(allocator) {
    }

    SkeletonRetargeting(const SkeletonRetargeting&) = delete;
    SkeletonRetargeting& operator=(const SkeletonRetargeting&) = delete;

    // 앞 내용을 버리고 skeleton의 본과 방식을 읽는다. 오류: 할당 실패(비어 있다).
    Result<void> Read(const Skeleton& skeleton) noexcept;
    void Clear() noexcept;

    // bones의 방식을 mode로 바꾼다. descendants면 스켈레톤 계층의 모든 자손도 바꾼다.
    // 오류(그대로다): 스켈레톤에 없는 본 NotFound, 본의 수와 방식의 수가 다른 에셋 CorruptData,
    // 할당 실패.
    Result<void> Set(Span<const Name> bones, BoneTranslationRetarget mode,
                     bool descendants) noexcept;

    // 본과 같은 차례다.
    const Array<BoneTranslationRetarget>& Modes() const noexcept {
        return modes_;
    }

    // Read 뒤에 값이 하나라도 바뀌었는지다.
    bool IsChanged() const noexcept {
        return changed_;
    }

private:
    Array<Name> names_;
    Array<int32> parents_;
    Array<BoneTranslationRetarget> modes_;
    bool changed_ = false;
};

} // namespace rocks::editor
