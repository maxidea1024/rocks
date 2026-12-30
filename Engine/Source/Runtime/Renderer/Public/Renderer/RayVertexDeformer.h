#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RayGeometryCache.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct ImportedBuffer;
struct RenderMesh;
struct SceneGpuFrame;

// 레코드 하나의 stream 칸 수다(location 둘씩). 배치는 Shared/RaySceneLayout.h이고
// RayVertexDeformer.cpp가 같은 값인지 확인한다.
inline constexpr uint32 RayDeformStreamUint4Count = 6;

// 메시의 정점 stream을 레코드의 칸(Shared/RaySceneLayout.h)으로 적는다. 메시에 없는 UV 쌍은 마지막
// 쌍을 되풀이하고, 나머지 없는 stream은 0이다(셰이더의 기본값). stream이 버퍼 하나에 모여 있지
// 않거나 셰이더가 읽지 못하는 형식·간격이면 거짓이다.
ROCKS_RENDERER_API bool
EncodeRayDeformStreams(const RenderMesh& mesh,
                       shader::ShaderUint4 (&streams)[RayDeformStreamUint4Count]) noexcept;

// 움직이는 표면 하나의 정점을 이번 그래프에 쓰는 일이다(Docs/Design/RayScene 4.7절).
struct RayVertexDeformJob {
    // 장면 행(지형이면 지형 테이블의 행)과 GPU Scene 행이다.
    uint32 row = 0;
    uint32 gpuRow = 0;
    RenderMeshId meshId;
    // 삼각형과 정점 수를 주는 메시다. 지형이면 PlanDeform이 그 크기의 격자로 채운다.
    const RenderMesh* mesh = nullptr;
    // 구획의 머티리얼로 WPO를 평가한다. 거짓이면 모두 엔진 기본 머티리얼로 평가한다(4.10절).
    bool worldOffset = true;
    // 지형이면 그 값이다(4.8절).
    RayTerrainGeometry terrain;
    // 결과다. 정점은 local 위치 float3이고, 삼각형이 있는 구획마다 차례로 메시의 정점 0이 놓인
    // byte가 sectionOffsets에 있다(자리는 부르는 쪽이 준다).
    GraphBuffer vertices;
    Span<uint32> sectionOffsets;
};

// 움직이는 표면의 정점을 쓰는 쪽이다. RaySceneGpu가 프레임마다 부르고, 머티리얼 셰이더를 아는
// RendererGpu가 구현한다. 그래프 하나에 객체 하나를 쓴다.
//
// 사용 예:
//   auto planned = deformer.PlanDeform(frame, job, imported);
//   if (planned && planned.Value()) { (void)jobs.TryPushBack(job); }
//   …
//   (void)deformer.AddDeformPass(frame, jobs, failures);
//
// 스레드: 렌더 lane 전용이다.
class RayVertexDeformer {
public:
    // job을 이번 그래프의 목록에 더한다. 메시의 버퍼나 셰이더가 준비되지 않았으면 거짓이고 목록은
    // 그대로다. 오류: 할당·그래프 실패(이번 프레임은 광선 추적 장면이 없다).
    virtual Result<bool> PlanDeform(const SceneGpuFrame& frame, RayVertexDeformJob& job,
                                    Array<ImportedBuffer>& imported) noexcept = 0;

    // 더한 일들(차례와 수가 같다)의 정점을 쓰는 pass를 넣고 결과를 채운다. 그래프를 실행하면서
    // 쓰지 못하면 failures를 하나 올린다(원자 접근). 오류는 위와 같다.
    virtual Result<void> AddDeformPass(const SceneGpuFrame& frame, Span<RayVertexDeformJob> jobs,
                                       uint32& failures) noexcept = 0;

protected:
    ~RayVertexDeformer() = default;
};

} // namespace rocks::render
