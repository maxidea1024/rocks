#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class TerrainSplineEdit;
struct TerrainSplineIndices;

namespace editor {

class EditorViewportProjection;
class SceneViewElements;

} // namespace editor

// 끝이 이어진 자리(점이나 점 메시의 socket)에서 앞쪽으로 접선 길이의 절반만큼 나간 접선 손잡이
// 하나다(Docs/Design/Terrain 8.12.5절, 8.13.8절).
struct TerrainSplineHandle {
    // 크기 방식이고 원근 화면일 때, 이 거리(물리 픽셀) 안이면 손잡이를 누른 것이다.
    static constexpr double GrabPixels = 8.0;

    // TerrainSplineEdit의 segment 번호와, 그 끝 쪽인지다.
    uint32 segment = 0;
    bool isEnd = false;
    // 이어진 자리와 손잡이의 world 자리다.
    Vec3d point{};
    Vec3d position{};

    // 같은 손잡이인지다. 자리는 보지 않는다.
    bool IsSame(const TerrainSplineHandle& other) const noexcept {
        return segment == other.segment && isEnd == other.isEnd;
    }

    // 고른 segment의 두 끝과, 고른 점에 이어진 segment의 그 쪽에 있는 손잡이를 out에 담는다(먼저
    // 비운다). 하나씩만 담는다. 오류: 할당 실패.
    static Result<void> Collect(const TerrainSplineEdit& edit, const TerrainSplineIndices& chosen,
                                Array<TerrainSplineHandle>& out) noexcept;

    // pixel에 가장 가까운 손잡이다. 없으면 null이다.
    static const TerrainSplineHandle* Find(Span<const TerrainSplineHandle> handles,
                                           const editor::EditorViewportProjection& projection,
                                           const Vec2d& pixel) noexcept;

    // 손잡이의 선과 점을 그린다. grabbed(null일 수 있다)는 노랑이다. 오류: 할당 실패.
    static Result<void> Append(Span<const TerrainSplineHandle> handles,
                               const TerrainSplineHandle* grabbed,
                               editor::SceneViewElements& elements) noexcept;

    // 고른 점마다 앞쪽을 가리키는 점선을 그린다. 오류: 할당 실패.
    static Result<void> AppendForwards(const TerrainSplineEdit& edit, Span<const uint32> points,
                                       editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
