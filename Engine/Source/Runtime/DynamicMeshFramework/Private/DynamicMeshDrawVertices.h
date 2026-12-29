#pragma once

#include <DynamicMeshFramework/DynamicMeshDrawOptions.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/MeshCornerTangents.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks::detail {

// 묶음 번호의 색이다. 0은 흰색이고, 나머지는 스물한 가지 색이 되풀이된다(UE SelectFColor).
ROCKS_DYNAMICMESHFRAMEWORK_API Color MeshGroupColor(uint32 group) noexcept;

// 편집 메시의 삼각형을 그릴 정점으로 바꾼다. 삼각형마다 정점 셋이고 서로 나눠 쓰지 않는다. 값이
// 없는 자리는 채운다: 법선은 면의 법선, 접선은 법선에 수직인 방향, UV는 0, 색은 흰색이다.
//
// 사용 예:
//   DynamicMeshDrawVertices drawn(allocator);
//   if (auto prepared = drawn.Prepare(mesh, options, layout.UvChannels()); !prepared) { ... }
//   if (auto made = drawn.Make(layout.Triangles()); !made) { ... }
//   desc.vertices = drawn.Vertices();
class ROCKS_DYNAMICMESHFRAMEWORK_API DynamicMeshDrawVertices {
public:
    explicit DynamicMeshDrawVertices(Allocator& allocator) noexcept;

    // 모든 삼각형을 봐야 아는 값(계산한 접선)을 만든다. mesh와 options는 이 객체보다 오래 산다.
    Result<void> Prepare(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options,
                         uint32 uvChannels) noexcept;

    // triangles의 정점을 차례로 만든다. 앞에 만든 정점은 지운다. 오류: float에 담을 수 없는 위치면
    // Overflow, 그 밖은 allocator 오류다.
    Result<void> Make(Span<const uint32> triangles) noexcept;

    Span<const SceneMeshVertex> Vertices() const noexcept {
        return vertices_.View();
    }

    // UV 채널 1–3이다. 쓰지 않는 채널은 비었다.
    Span<const Vec2> ExtraUvs(usize channel) const noexcept {
        return extraUvs_[channel].View();
    }

private:
    void AddTriangle(uint32 triangle) noexcept;
    Vec3 NormalAt(uint32 triangle, uint32 corner, const Vec3& face) const noexcept;
    void WriteTangent(uint32 triangle, uint32 corner, SceneMeshVertex& vertex) const noexcept;
    // 삼각형이 한 색이면 그 색이다.
    Color UniformColor(uint32 triangle) const noexcept;
    Color ColorOf(uint32 element) const noexcept;

    const DynamicMesh* mesh_ = nullptr;
    const DynamicMeshDrawOptions* options_ = nullptr;
    MeshCornerTangents tangents_;
    Array<SceneMeshVertex> vertices_;
    Array<Vec2> extraUvs_[SceneMeshDesc::MaxExtraUvs];
    uint32 uvChannels_ = 1;
};

} // namespace rocks::detail
