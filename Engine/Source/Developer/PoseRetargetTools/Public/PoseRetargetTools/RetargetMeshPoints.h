#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class MeshSource;

// 메시의 정점을 어느 본에 묶였는지로 모은 것이다(Docs/Design/PoseRetarget 7.4절). Mesh 방식이
// 본마다 정점의 무게중심을 구할 때 쓴다. 정점은 가장 무거운 본에 든다. 정점을 그대로 들지 않고 본의
// 짝마다 합만 들고 있으므로, pose가 바뀌어도 정점을 다시 읽지 않는다.
//
//   RetargetMeshPoints points(allocator);
//   if (auto built = points.Build(source, boneCount); !built) { return built; }
//   side.points = &points;
class ROCKS_POSERETARGETTOOLS_API RetargetMeshPoints {
public:
    // dominant에 든 정점들의 합 가운데 bone이 끄는 몫이다.
    struct Part {
        uint32 dominant = 0;
        uint32 bone = 0;
        // 메시의 기준 pose에서 정점의 자리에 가중치를 곱해 더한 것이다(cm).
        Vec3d weightedPosition = Vec3d::Zero();
        double weight = 0.0;
    };

    explicit RetargetMeshPoints(Allocator& allocator) noexcept : parts_(allocator) {
    }

    // mesh의 정점과 기본 가중치를 읽는다. boneCount는 메시의 본 수다. 가중치가 없는 메시면 비어
    // 있게 된다. 오류: CorruptData(본 수를 넘는 번호), OutOfMemory. 실패하면 비어 있다.
    Result<void> Build(const MeshSource& mesh, uint32 boneCount) noexcept;

    bool IsEmpty() const noexcept {
        return parts_.IsEmpty();
    }

    Span<const Part> Parts() const noexcept {
        return parts_.View();
    }

private:
    Array<Part> parts_;
};

} // namespace rocks
