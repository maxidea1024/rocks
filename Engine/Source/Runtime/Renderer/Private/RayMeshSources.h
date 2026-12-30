#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayVertexDeformer.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct ImportedBuffer;
struct MeshPassParameters;
struct RenderMesh;
struct SceneGpuFrame;

// 머티리얼 CS가 정점과 index를 직접 읽는 메시 하나다. 지형의 격자는 정점 버퍼가 없다.
struct RayMeshSource {
    const RenderMesh* mesh = nullptr;
    const MeshPassParameters* parameters = nullptr;
    GraphBuffer vertices;
    GraphBuffer indices;
    // 레코드의 stream 칸이다(Shared/RaySceneLayout.h).
    shader::ShaderUint4 streams[RayDeformStreamUint4Count] = {};
};

// 광선 추적 장면의 머티리얼 CS(마스크, 히트의 표면)가 한 그래프에서 읽는 메시들이다. 그래프마다
// 객체 하나를 쓴다.
//
// 사용 예:
//   auto number = sources.Find(frame, mesh, imported);       // IsNumber가 거짓이면 건너뛴다
//   (void)sources.CreateParameters(graph, base, accesses);   // pass를 넣기 전에 한 번
//   dispatch.parameters = sources[number.Value()].parameters;
class RayMeshSources {
public:
    // 버퍼가 아직 준비되지 않았다.
    static constexpr uint32 NotReady = NumericLimits<uint32>::Max();
    // 셰이더가 읽지 못하는 정점 형식이거나 stream이 버퍼 하나에 모여 있지 않다.
    static constexpr uint32 Unreadable = NotReady - 1;
    // 버퍼를 만들지 못했거나 놓았다. 기다려도 준비되지 않는다.
    static constexpr uint32 Lost = NotReady - 2;

    // 위의 값이 아니라 메시의 번호인가다.
    static constexpr bool IsNumber(uint32 value) noexcept {
        return value < Lost;
    }

    explicit RayMeshSources(Allocator& allocator) noexcept : sources_(allocator) {
    }

    // 메시의 번호나 위의 세 값이다. mesh의 주소는 그래프를 다 만들 때까지 그대로여야 한다. 오류:
    // 할당·그래프 실패.
    Result<uint32> Find(const SceneGpuFrame& frame, const RenderMesh& mesh,
                        Array<ImportedBuffer>& imported) noexcept;

    // 지형 격자의 번호나 NotReady, Lost다.
    Result<uint32> FindTerrain(const SceneGpuFrame& frame, const RenderMesh& grid,
                               const RayTerrainGeometry& terrain,
                               Array<ImportedBuffer>& imported) noexcept;

    // 메시마다 base를 복사해 정점(rayDeformVertices)과 index(rayDeformIndices)를 더하고 그 접근을
    // 선언한다. 오류: 할당·그래프 실패.
    Result<void> CreateParameters(RenderGraph& graph, const MeshPassParameters& base,
                                  GraphPassAccesses& accesses) noexcept;

    const RayMeshSource& operator[](uint32 number) const noexcept {
        return sources_[number];
    }

private:
    uint32 NumberOf(const RenderMesh& mesh) const noexcept;
    Result<uint32> Import(const SceneGpuFrame& frame, RayMeshSource& source,
                          Array<ImportedBuffer>& imported) noexcept;

    Array<RayMeshSource> sources_;
};

} // namespace rocks::render
