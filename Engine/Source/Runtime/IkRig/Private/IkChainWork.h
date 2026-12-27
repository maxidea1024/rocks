#pragma once

#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkSolverWork.h>

namespace rocks {

// 사슬을 푸는 솔버들이 함께 쓰는 작업 메모리다. pose에서 사슬을 꺼내 고친 뒤 한꺼번에 돌려준다.
class IkChainWork : public IkSolverWork {
public:
    explicit IkChainWork(Allocator& allocator) noexcept
        : positions(allocator), rotations(allocator) {
    }

    Result<void> Reserve(usize boneCount) noexcept {
        if (auto sized = positions.TryResize(boneCount); !sized) {
            return sized;
        }

        return rotations.TryResize(boneCount);
    }

    // chain의 component 자리를 담는다.
    void Read(const IkPose& pose, Span<const uint32> chain) noexcept {
        ROCKS_ASSERT(chain.Size() == positions.Size());
        for (usize link = 0; link < chain.Size(); ++link) {
            positions[link] = pose.Component(chain[link]).translation;
            rotations[link] = pose.Component(chain[link]).rotation;
        }
    }

    // 첫 본의 자리를 중심으로 사슬 전체를 돌린다.
    void Rotate(const Quatd& turn) noexcept {
        const Vec3d origin = positions[0];
        for (usize link = 0; link < positions.Size(); ++link) {
            positions[link] = origin + turn.RotateVector(positions[link] - origin);
            rotations[link] = turn * rotations[link];
        }
    }

    Array<Vec3d> positions;
    Array<Quatd> rotations;
};

} // namespace rocks
