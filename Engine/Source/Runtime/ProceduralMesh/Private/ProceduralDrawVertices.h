#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks::detail {

// 구간의 정점을 그릴 정점(SceneMeshVertex와 UV 1–3)으로 옮긴 값이다(Docs/Design/DynamicMesh 4.4절).
// 그릴 수 없는 값은 고친다: 길이가 0이거나 유한하지 않은 법선은 (0, 0, 1), 접선은 법선에 수직인
// 방향, 유한하지 않은 UV는 0이다. 위치는 유한해야 한다(쓸 수 있는 구간만 넣는다).
//
// 사용 예:
//   ProceduralDrawVertices drawn(allocator);
//   if (drawn.Reserve(section.vertices.Size())) {
//       drawn.Append(section);
//       desc.vertices = drawn.Vertices();
//       desc.extraUvs[0] = drawn.ExtraUvs(0);
//   }
class ROCKS_PROCEDURALMESH_API ProceduralDrawVertices {
public:
    explicit ProceduralDrawVertices(Allocator& allocator) noexcept;

    // 정점 count개의 자리를 잡는다.
    Result<void> Reserve(usize count) noexcept;
    // section의 정점을 뒤에 붙인다. 자리는 Reserve로 먼저 잡는다.
    void Append(const ProceduralMeshSection& section) noexcept;

    Span<const SceneMeshVertex> Vertices() const noexcept {
        return vertices_.View();
    }

    // UV 채널 1–3이다. 다음 Append까지 쓸 수 있다.
    Span<const Vec2> ExtraUvs(usize channel) const noexcept {
        return extraUvs_[channel].View();
    }

    // 값을 고친 정점의 수다.
    usize Repaired() const noexcept {
        return repaired_;
    }

private:
    Array<SceneMeshVertex> vertices_;
    Array<Vec2> extraUvs_[SceneMeshDesc::MaxExtraUvs];
    usize repaired_ = 0;
};

} // namespace rocks::detail
