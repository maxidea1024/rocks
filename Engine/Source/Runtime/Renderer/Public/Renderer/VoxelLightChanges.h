#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/VoxelConeTracing.h>

// 지난 주입 뒤 바뀐 광원이 닿는 범위다(Docs/Design/Renderer 36.7.7절). 범위 밖 voxel의 직접광은
// 그대로이므로 다시 주입하지 않는다.
//
// 사용 예(주입 프레임마다):
//   VoxelLightChanges changes(allocator);
//   changes.Collect(before, beforeRows, now, nowRows);
//   if (changes.Everywhere()) { /* 전부 다시 주입한다 */ }
//   if (changes.Touches(pageMin, pageMax)) { /* 이 페이지만 다시 주입한다 */ }
namespace rocks::render {

class ROCKS_RENDERER_API VoxelLightChanges {
public:
    explicit VoxelLightChanges(Allocator& allocator) noexcept;

    // 두 목록을 행 번호로 짝지어(두 행 목록 모두 오름차순이고 광원 목록과 수가 같다) 값이 다르거나
    // 한쪽에만 있는 광원을 모은다. 움직인 광원은 옛 자리와 새 자리를 모두 넣는다. 오류: 할당 실패,
    // 수가 다르면 InvalidArgument.
    Result<void> Collect(Span<const VoxelInjectLight> before, Span<const uint32> beforeRows,
                         Span<const VoxelInjectLight> now, Span<const uint32> nowRows) noexcept;

    // directional이나 반경이 없는 광원이 바뀌어 모든 voxel이 달라지는가다.
    bool Everywhere() const noexcept {
        return everywhere_;
    }

    // 바뀐 광원이 하나도 없는가다.
    bool IsEmpty() const noexcept {
        return !everywhere_ && spheres_.IsEmpty();
    }

    // world 상자 [min, max]가 바뀐 광원의 반경에 닿는가다. Everywhere면 늘 참이다.
    bool Touches(const Vec3d& min, const Vec3d& max) const noexcept;

private:
    struct Sphere {
        Vec3d center;
        double radius = 0.0;
    };

    Result<void> Add(const VoxelInjectLight& light) noexcept;

    Array<Sphere> spheres_;
    bool everywhere_ = false;
};

} // namespace rocks::render
