#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MeshOperations/MeshBindBone.h>

namespace rocks {

// 본마다의 모양이다: 본에서 자식 본들까지의 선분이고, 자식이 없으면 점이다(UE
// FTransformHierarchyQuery의 bone fan).
class BoneFans {
public:
    explicit BoneFans(Allocator& allocator) noexcept
        : ends_(allocator), begins_(allocator), positions_(allocator) {
    }

    // 오류: BindSkin의 본 검사 InvalidArgument, 할당 실패.
    Result<void> Build(Span<const MeshBindBone> bones) noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(positions_.Size());
    }
    bool IsEnd(uint32 bone) const noexcept {
        return begins_[bone] == begins_[bone + 1];
    }
    const Vec3d& Start(uint32 bone) const noexcept {
        return positions_[bone];
    }
    // 선분들의 다른 끝이다. 자식이 없으면 본의 자리 하나다.
    Span<const Vec3d> Ends(uint32 bone) const noexcept;
    double Distance(uint32 bone, const Vec3d& point) const noexcept;

private:
    // 자식 본의 자리를 부모 차례로 이은 것이다.
    Array<Vec3d> ends_;
    Array<uint32> begins_;
    Array<Vec3d> positions_;
};

} // namespace rocks
