#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RayGeometryStorage.h>
#include <Renderer/SceneTableBuffer.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

struct ImportedBuffer;
struct RayGeometry;
struct RaySceneViewInstances;
struct RayVertexDeformJob;
struct RenderMesh;
struct SceneGpuFrame;
class RayGeometryCache;
class RayOpacityCache;
class RayOpacityEvaluator;
class RayVertexDeformer;
class RaySceneInstances;
class RendererRayScenes;
class RenderMeshTable;
class ShaderSet;

// 한 번에 빌드하는 BLAS들의 scratch 상한이다. 메시 하나가 더 크면 혼자 빌드한다.
inline constexpr uint64 RayBuildScratchBytes = 64ull * 1024 * 1024;

// TLAS 버퍼들의 크기를 정하는 인스턴스 수의 단위다(UE FRayTracingScene::Update).
inline constexpr uint32 RaySceneInstanceStep = 8192;

// 광선을 쏘는 셰이더가 묶는 자원이다(RayTracing/RaySceneCommon.rsh). 그것을 준비한 그래프의 pass를
// 넣는 동안만 쓴다.
struct RaySceneBinding {
    // rayScene(TLAS), rayGeometries(RGBA32Uint), rayTriangles(raw)다.
    GraphBufferView scene;
    GraphBufferView geometries;
    GraphBufferView triangles;
    // 광선 시작의 원점(world — view 카메라)이다.
    Vec3d origin;
    uint32 instanceCount = 0;
    // 광선에 보이는 반투명한 구획, 물의 구획, 표면 아래로 빛이 드나드는 구획이 있다.
    bool translucents = false;
    bool waters = false;
    bool subsurfaces = false;
    // TLAS에 든 인스턴스와 구획 레코드, 불투명도 테이블의 내용의 지문이다. BLAS나 불투명도가 늦게
    // 준비되거나 텍스처의 큰 mip으로 다시 구해도 바뀐다. 자리는 들지 않는다.
    uint64 contents = 0;
};

struct RaySceneStats {
    // 살아 있는 BLAS와 그 저장소의 byte다.
    uint32 geometries = 0;
    uint64 storageBytes = 0;
    // 이번 프레임에 빌드한 메시와 삼각형, 다음 프레임으로 미룬 메시다.
    uint32 builtGeometries = 0;
    uint32 builtTriangles = 0;
    uint32 waitingGeometries = 0;
    // 이번 프레임에 정점을 다시 쓰고 갱신한 움직이는 표면과 삼각형이다. 처음 빌드한 것은 위에 든다.
    uint32 updatedGeometries = 0;
    uint64 updatedTriangles = 0;
    // 이번 프레임의 view들에 넣은 인스턴스와, 거리·크기로 뺀 인스턴스다.
    uint32 instances = 0;
    uint32 culledInstances = 0;
    // 마스크의 불투명도 테이블과, 그 가운데 아직 다 구하지 않은 것, 그 byte다.
    uint32 opacityTables = 0;
    uint32 waitingOpacityTables = 0;
    uint64 opacityBytes = 0;
};

// 열린 CS들이다. 엔진 집합에 없거나 장치가 광선 추적을 지원하지 않으면 IsOpen이 거짓이다.
struct RaySceneShaders {
    PostShaderPass triangleBuild;
    PostShaderPass instanceFill;
    PostShaderPass traceSample;

    bool IsOpen() const noexcept {
        return triangleBuild.map != nullptr;
    }
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound, 장치가 받지 않으면 Unsupported다(out은 그대로다).
ROCKS_RENDERER_API Result<void> OpenRaySceneShaders(Allocator& allocator, ShaderSet& shaders,
                                                    RaySceneShaders& out) noexcept;

// 하드웨어 광선 추적 장면의 GPU 쪽이다(Docs/Design/RayScene 4장): 메시와 움직이는 인스턴스마다의
// BLAS와 삼각형 테이블,
// 장면마다의 구획 테이블, view마다의 TLAS를 렌더 그래프로 만든다. 무엇을 넣을지는
// RendererRayScenes가 정한다. RendererGpu가 하나를 갖는다.
//
// 사용 예(GPU Scene·morph·천 갱신 뒤, 광선을 쏘는 pass 앞):
//   (void)rayScenes.Prepare(frame, renderer.RayScenes(), scene, renderer.Meshes(), instances,
//                           &deformer, &evaluator, imported);
//   if (const RaySceneBinding* binding = rayScenes.FindBinding(scene, view.id)) { ... }
//   rayScenes.Release(device, retired);          // 장치를 닫을 때
//
// 빌드가 실행되지 않았으면(그래프 실패) 다음 Prepare가 모두 다시 빌드한다. 장치가 거절한 메시는 Log
// Error로 알리고 다시 넣지 않는다.
//
// 스레드: 렌더 lane 전용이다. 실행 중인 그래프의 pass는 원자 값으로만 결과를 남긴다.
class ROCKS_RENDERER_API RaySceneGpu {
public:
    explicit RaySceneGpu(Allocator& allocator) noexcept;
    RaySceneGpu(const RaySceneGpu&) = delete;
    RaySceneGpu& operator=(const RaySceneGpu&) = delete;

    void SetShaders(RaySceneShaders&& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.IsOpen();
    }

    // 장면의 view들이 쓸 TLAS를 이 그래프에 넣는다. gpuSceneInstances는 GPU Scene 항목의
    // RGBA32Float 읽기 view이고, deformer는 움직이는 표면의 정점을 쓰고(null이면 그 표면은 장면에
    // 없다), evaluator는 마스크의 불투명도 테이블을 쓰고(null이면 이번 프레임에 쓰지 않는다),
    // imported는 이 그래프에 들인 메시 버퍼 목록이다. rayScenes가 꺼져 있으면 자원을 놓는다.
    // 오류: 할당·장치·그래프 실패(그 장면은 이 프레임에 Binding이 없다).
    Result<void> Prepare(const SceneGpuFrame& frame, RendererRayScenes& rayScenes,
                         RenderSceneId scene, const RenderMeshTable& meshes,
                         GraphBufferView gpuSceneInstances, RayVertexDeformer* deformer,
                         RayOpacityEvaluator* evaluator, Array<ImportedBuffer>& imported) noexcept;

    // 마지막 프레임의 Prepare가 준비한 view의 장면이다. 없으면 null이다.
    const RaySceneBinding* FindBinding(RenderSceneId scene, ViewId view) const noexcept;

    // 추적 대조 CS를 넣는다(시험·진단 — RayTracing/RaySceneTraceSample.rsf). inputs는 광선마다 48
    // byte이고, 결과는 광선마다 48 byte인 raw 버퍼다.
    Result<GraphBuffer> AddTraceSamplePass(const SceneGpuFrame& frame,
                                           const RaySceneBinding& binding, Span<const uint8> inputs,
                                           uint32 rayCount) noexcept;

    const RaySceneStats& Stats() const noexcept {
        return stats_;
    }

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

private:
    // RayGeometryCache의 칸 하나의 BLAS다.
    struct Geometry {
        // 0이면 없다.
        uint64 serial = 0;
        uint64 updateScratchBytes = 0;
        RayStorageRange storage;
        graphics::BufferViewHandle view;
        uint64 address = 0;
        // 장치가 빌드를 거절한 serial이다(원자 접근 — 그래프를 실행하는 스레드가 쓴다).
        uint64 rejectedSerial = 0;
    };

    struct SceneTable {
        RenderSceneId scene;
        SceneTableBuffer geometries;
        // 구획 레코드가 바뀔 때마다 오른다.
        uint64 serial = 0;
    };

    struct ViewBinding {
        RenderSceneId scene;
        ViewId view;
        RaySceneBinding binding;
    };

    struct Build;
    struct DeformPlan;
    enum class BuildReadiness : uint8;

    void BeginFrame(const SceneGpuFrame& frame, RayGeometryCache& cache,
                    RayOpacityCache& opacity) noexcept;
    void ReleaseGeometry(graphics::Device& device, Geometry& geometry) noexcept;
    Result<void> SyncGeometries(const SceneGpuFrame& frame, RayGeometryCache& cache) noexcept;
    Result<void> BuildGeometries(const SceneGpuFrame& frame, RayGeometryCache& cache,
                                 const RenderMeshTable& meshes, RayVertexDeformer* deformer,
                                 Array<ImportedBuffer>& imported) noexcept;
    Result<void> PlanDeforms(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                             const RenderMeshTable& meshes, RayVertexDeformer* deformer,
                             Array<ImportedBuffer>& imported, DeformPlan& plan) noexcept;
    Result<void> PrepareUpdates(const SceneGpuFrame& frame, RayGeometryCache& cache,
                                const DeformPlan& plan, Array<ImportedBuffer>& imported,
                                Array<Build>& builds) noexcept;
    Result<BuildReadiness> PrepareBuild(const SceneGpuFrame& frame, const RayGeometry& geometry,
                                        const RenderMesh& mesh, const RayVertexDeformJob* deform,
                                        Array<ImportedBuffer>& imported, Build& out) noexcept;
    Result<BuildReadiness> FillSections(const SceneGpuFrame& frame, const RayGeometry& geometry,
                                        const RenderMesh& mesh, const RayVertexDeformJob* deform,
                                        Array<ImportedBuffer>& imported, Build& out) noexcept;
    Result<void> GrowTriangles(const SceneGpuFrame& frame, uint32 count,
                               RayOpacityCache& opacity) noexcept;
    Result<void> EvaluateOpacity(const SceneGpuFrame& frame, RayOpacityCache& opacity,
                                 const RenderMeshTable& meshes, RayOpacityEvaluator* evaluator,
                                 Array<ImportedBuffer>& imported) noexcept;
    Result<void> AddTrianglePass(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                                 Span<const Build> builds) noexcept;
    Result<void> AddBuildPass(const SceneGpuFrame& frame, Span<const Build> builds) noexcept;
    Result<void> AddView(const SceneGpuFrame& frame, const RayGeometryCache& cache,
                         const RaySceneInstances& instances, const RaySceneViewInstances& view,
                         GraphBufferView gpuSceneInstances, RaySceneBinding& out) noexcept;
    SceneTable* FindTable(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    RaySceneShaders shaders_;
    RayGeometryStorage storage_;
    Array<Geometry> geometries_;
    Array<SceneTable> tables_;
    Array<ViewBinding> bindings_;
    // 삼각형 테이블과, 이번 그래프의 그것이다.
    RenderHandle triangles_;
    uint32 triangleCapacity_ = 0;
    GraphBuffer trianglesInGraph_;
    bool trianglesGrown_ = false;
    bool trianglesFullReported_ = false;
    bool buildFailureReported_ = false;
    uint64 preparedFrame_ = NumericLimits<uint64>::Max();
    // 이번 그래프에 넣은 빌드 pass 수와, 실행된 수와 실패한 수(원자 접근)다.
    uint32 declaredBuilds_ = 0;
    uint32 executedBuilds_ = 0;
    uint32 failedBuilds_ = 0;
    // 정점을 쓰지 못한 dispatch 수(원자 접근)다. 있으면 그 프레임의 장면은 비어 있다.
    uint32 failedDeforms_ = 0;
    // 이번 그래프에 넣은 불투명도 pass 수와 모두 쓴 수(원자 접근)다. 다르면 다시 구한다.
    uint32 declaredOpacity_ = 0;
    uint32 completedOpacity_ = 0;
    // pass를 다 넣지 못했다. 다음 프레임에 모두 다시 빌드한다.
    bool incomplete_ = false;
    // 지금 준비하는 장면에 다음 프레임이 이어서 만들 BLAS가 있다.
    bool hasGeometriesLeft_ = false;
    bool fastBuild_ = false;
    RaySceneStats stats_;
};

} // namespace rocks::render
