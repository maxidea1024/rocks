#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RadiaWorldProbeLayout.h>

// world probe 캐시의 GPU 자원과 pass다(Docs/Design/Renderer 37.5n절, UE LumenRadianceCache).
// view마다 카메라 둘레의 probe를 갖고, 화면 probe가 읽을 것만 자리를 주고 정한 양만큼 다시
// 추적한다. 렌더 lane에서만 부른다.
//
// 사용 예(화면 probe를 놓은 뒤):
//   auto read = worldProbes.Record(frame, lightingShaders, probeInputs, probeTargets);
//   ... read.Value()를 읽는 pass ...
namespace rocks::render {

struct SceneGpuFrame;

// 열린 CS들이다. 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaWorldProbeShaders {
    RadiaProbeShaderPass mark;
    RadiaProbeShaderPass reuse;
    RadiaProbeShaderPass allocate;
    RadiaProbeShaderPass settle;
    RadiaProbeShaderPass rank;
    RadiaProbeShaderPass budget;
    RadiaProbeShaderPass select;
    RadiaProbeShaderPass trace;
    // 하드웨어 광선 추적이다. 셰이더 집합이나 장치가 받지 않으면 닫혀 있고 trace를 쓴다.
    RadiaProbeShaderPass rayTrace;
    RadiaProbeShaderPass filter;

    bool IsOpen() const noexcept {
        return filter.shader.map != nullptr;
    }
};

// 셰이더를 연다. 오류: 집합에 없으면 NotFound(out은 그대로다), 그 밖에는 자원 map 오류다.
ROCKS_RENDERER_API Result<void> OpenRadiaWorldProbes(Allocator& allocator, ShaderSet& shaders,
                                                     const SharedConstantSlotTable& slots,
                                                     RadiaWorldProbeShaders& out) noexcept;

// view 하나의 자원이다(시험·진단의 되읽기). 없으면 모두 null이다.
struct RadiaWorldProbeHandles {
    // 마지막 갱신의 칸 표와, 그 앞 갱신의 것이다.
    RenderHandle cells;
    RenderHandle previousCells;
    RenderHandle state;
    RenderHandle radiance;
    RenderHandle hitDistance;
    RadiaWorldProbeLayout layout;
    // 그 갱신의 번호다.
    uint32 number = 0;
};

// 화면 probe가 아닌 것이 읽을 probe를 고른다(37.5p절 RDD140).
class RadiaWorldProbeMarker {
public:
    // 읽을 칸에 RadiaWorldProbeMarked를 쓰는 pass를 넣는다. table은 격자의 자리, cells는 쓰는 칸
    // 표다(RadiaWorldProbePlacement.rsh). 부르기 전에 모든 칸이 "없음"이다.
    virtual Result<void> Mark(const SceneGpuFrame& frame, GraphBufferView table,
                              GraphBufferView cells) noexcept = 0;

protected:
    ~RadiaWorldProbeMarker() = default;
};

class ROCKS_RENDERER_API RadiaWorldProbeGpu {
public:
    explicit RadiaWorldProbeGpu(Allocator& allocator) noexcept : views_(allocator) {
    }

    RadiaWorldProbeGpu(const RadiaWorldProbeGpu&) = delete;
    RadiaWorldProbeGpu& operator=(const RadiaWorldProbeGpu&) = delete;

    void SetShaders(RadiaWorldProbeShaders&& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.IsOpen();
    }

    // 오래 갱신하지 않은 view의 자원을 놓는다.
    void Collect(const SceneGpuFrame& frame) noexcept;

    // view의 probe를 갱신하는 pass를 넣고 읽을 자원을 준다. targets는 이 그래프에서 놓은 화면
    // probe다. view마다 프레임에 한 번이다. 오류: 열지 않은 셰이더나 빈 입력이면 InvalidArgument,
    // 그 밖에는 할당·파이프라인·그래프 오류다(다음 갱신이 처음부터 만든다).
    Result<RadiaWorldProbeBinding> Record(const SceneGpuFrame& frame,
                                          const RadiaLightingShaders& lighting,
                                          const RadiaProbeInputs& inputs,
                                          const RadiaProbeTargets& targets) noexcept;

    // 위와 같되 화면 probe가 읽을 칸 대신 marker가 고른 칸을 갱신한다. inputs의 화면 자원과
    // layout은 읽지 않는다.
    Result<RadiaWorldProbeBinding> Record(const SceneGpuFrame& frame,
                                          const RadiaLightingShaders& lighting,
                                          const RadiaProbeInputs& inputs,
                                          RadiaWorldProbeMarker& marker) noexcept;

    RadiaWorldProbeHandles Handles(RenderSceneId scene, ViewId view) const noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct ViewEntry {
        RenderSceneId scene;
        ViewId view;
        RadiaWorldProbePlacement placement;
        // 칸 표 둘을 번갈아 쓴다. current가 마지막 갱신의 것이다.
        RenderHandle cells[2];
        uint32 current = 0;
        RenderHandle state;
        RenderHandle tracedRadiance;
        RenderHandle hitDistance;
        RenderHandle radiance;
        uint64 lastFrame = NumericLimits<uint64>::Max();
    };

    // 한 갱신 동안만 쓰는 그래프 자원이다.
    struct Work;

    ViewEntry* FindEntry(RenderSceneId scene, ViewId view) noexcept;
    static void ReleaseEntry(ViewEntry& entry, Array<RenderHandle>& retired) noexcept;
    static bool IsReady(const RenderHandleTable& handles, const ViewEntry& entry) noexcept;
    static Result<void> CreateResources(const SceneGpuFrame& frame,
                                        const RadiaWorldProbeLayout& layout, ViewEntry& entry,
                                        Work& work) noexcept;
    static Result<void> ImportResources(const SceneGpuFrame& frame, const ViewEntry& entry,
                                        Work& work) noexcept;
    // marker가 null이면 targets의 화면 probe가 읽을 칸을 표시한다.
    Result<RadiaWorldProbeBinding> Update(const SceneGpuFrame& frame,
                                          const RadiaLightingShaders& lighting,
                                          const RadiaProbeInputs& inputs,
                                          const RadiaProbeTargets& targets,
                                          RadiaWorldProbeMarker* marker) noexcept;
    Result<RadiaWorldProbeBinding>
    UpdateView(const SceneGpuFrame& frame, const RadiaLightingShaders& lighting,
               const RadiaProbeInputs& inputs, const RadiaProbeTargets& targets,
               RadiaWorldProbeMarker* marker, ViewEntry& entry) noexcept;

    RadiaWorldProbeShaders shaders_;
    Array<ViewEntry> views_;
};

} // namespace rocks::render
