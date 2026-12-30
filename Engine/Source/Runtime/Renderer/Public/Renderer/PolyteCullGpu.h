#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteCullCounters.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/ReadbackRing.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

struct PolyteBinding;
struct SceneGpuFrame;

// culling 한 번의 입력이다. 모두 이 그래프의 것이다.
struct PolyteCullInputs {
    // GPU Scene 항목, 인스턴스 묶음의 값, InstanceCustomData(스플라인 메시의 값)다. 모두
    // RGBA32Float이고 있어야 한다. 묶음이나 스플라인 메시가 없는 장면도 0 하나를 준다.
    GraphBufferView scene;
    // skin 자료(SkinRecords.h — RGBA32Float)다. 스킨 메시가 없으면 null이어도 된다.
    GraphBufferView skin;
    GraphBufferView instanceGroups;
    GraphBufferView instanceCustomData;
    const PolyteBinding* meshes = nullptr;
    // CPU 가시성이 고른 것 가운데 Polyte로 그리는 인스턴스다. view는 views의 번호다.
    Span<const PolyteCullCandidate> candidates;
    Span<const PolyteCullView> views;
    // 이전 프레임의 furthest HZB다. null이면 가림을 보지 않고, 그때는 Post가 없다.
    GraphTextureView previousHzb;
};

// culling의 결과다. 만든 그래프에서만 쓴다. 배치는 Shared/PolyteCullLayout.h다.
struct PolyteCullOutput {
    // 카운터와 보이는 cluster 목록(raw)이다. 볼 인스턴스가 없으면 null이다. hasVoxels면 목록 뒤에
    // 하드웨어로 그릴 voxel cluster의 번호가 이어진다.
    GraphBuffer state;
    GraphBuffer visible;
    // culling이 읽은 GPU Scene 항목, skin 자료, 붙임 표, InstanceCustomData, view 표다. 래스터가
    // 같은 것을 읽는다.
    GraphBufferView scene;
    GraphBufferView skin;
    GraphBufferView attachments;
    GraphBufferView instanceCustomData;
    GraphBufferView views;
    PolyteCullCapacity capacity;
    // 고른 메시들에 voxel cluster가 있을 수 있다.
    bool hasVoxels = false;
    // Post를 불러야 한다(가림을 보았다).
    bool needsPost = false;

    bool IsEmpty() const noexcept {
        return visible.IsNull();
    }
};

// 화면마다 그릴 Polyte cluster를 GPU로 고른다(Docs/Design/Polyte 5.3–5.4절, UE FRenderer
// AddPass_InstanceHierarchyAndClusterCull). 목록의 용량은 GPU가 센 값을 몇 프레임 뒤 읽어 늘린다.
//
// 사용 예(렌더 lane):
//   culling.Collect(device, settings);                // 그래프 기록 전
//   culling.Request(device, handles, retired);
//   auto out = culling.AddMain(frame, settings, inputs);
//   ... Main의 cluster를 그리고 현재 HZB를 만든다 ...
//   (void)culling.AddPost(frame, currentHzb);
//   ... Post가 더한 cluster를 그린다 ...
//   (void)culling.AddCounters(frame);
//
// 한 그래프에서 AddMain, AddPost, AddCounters를 한 차례씩 부른다. 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteCullGpu {
public:
    explicit PolyteCullGpu(Allocator& allocator) noexcept;
    PolyteCullGpu(const PolyteCullGpu&) = delete;
    PolyteCullGpu& operator=(const PolyteCullGpu&) = delete;

    // 엔진 셰이더에서 CS들을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.counters.map != nullptr;
    }

    // Main pass들을 넣는다. 오류: views가 비었거나 너무 많거나, 후보의 view가 범위 밖이거나, 묶음
    // 값이 없으면 InvalidArgument, 할당·그래프·파이프라인 오류(그때 결과는 비어 있다).
    Result<PolyteCullOutput> AddMain(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                     const PolyteCullInputs& inputs) noexcept;

    // Main이 보류한 것을 현재 furthest HZB로 다시 본다. AddMain의 needsPost가 거짓이면 무동작이다.
    Result<void> AddPost(const SceneGpuFrame& frame, GraphTextureView currentHzb) noexcept;

    // 카운터를 CPU로 보낼 판에 옮긴다. 볼 인스턴스가 없었으면 무동작이다.
    Result<void> AddCounters(const SceneGpuFrame& frame) noexcept;

    // 다 온 카운터를 읽어 용량을 늘린다. 기록 중이 아닐 때 부른다.
    void Collect(graphics::Device& device, const PolyteSettings& settings) noexcept;

    // 직전 그래프의 판을 장치에 요청한다. 기록 중이 아닐 때 부른다.
    void Request(graphics::Device& device, RenderHandleTable& handles,
                 Array<RenderHandle>& retired) noexcept;

    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    // 마지막으로 읽은 카운터와 지금의 용량이다.
    const PolyteCullCounters& Counters() const noexcept {
        return counters_;
    }

    // 용량을 넘은 카운터를 읽은 횟수다. 넘친 프레임은 cluster가 빠졌을 수 있다.
    uint64 Overflows() const noexcept {
        return overflows_;
    }

    const PolyteCullCapacity& Capacity() const noexcept {
        return capacity_;
    }

    // 처음 용량을 정한다(시험 — 넘침을 만든다).
    void SetCapacity(const PolyteCullCapacity& capacity) noexcept {
        capacity_ = capacity;
    }

private:
    struct Shaders {
        PostShaderPass instances;
        PostShaderPass nodes;
        PostShaderPass clusters;
        PostShaderPass arguments;
        PostShaderPass counters;
    };

    // 이번 그래프의 자원이다.
    struct Lists {
        GraphBuffer state;
        GraphBuffer nodes;
        GraphBuffer clusters;
        GraphBuffer visible;
        GraphBuffer postInstances;
        GraphBuffer arguments;
        GraphBufferView scene;
        GraphBufferView skin;
        GraphBufferView instanceGroups;
        GraphBufferView instanceCustomData;
        GraphBufferView candidates;
        GraphBufferView views;
        const PolyteBinding* meshes = nullptr;
        PolyteCullCapacity capacity;
        uint32 candidateCount = 0;
        bool needsPost = false;
    };

    Result<void> CreateLists(const SceneGpuFrame& frame, const PolyteSettings& settings,
                             const PolyteCullInputs& inputs) noexcept;
    Result<void> AddPhase(const SceneGpuFrame& frame, uint32 phase, GraphTextureView hzb) noexcept;
    void Accept(const PolyteCullCounters& counters, const PolyteSettings& settings) noexcept;

    Allocator* allocator_;
    Shaders shaders_;
    Lists lists_;
    PolyteCullCapacity capacity_;
    PolyteCullCounters counters_;
    uint64 overflows_ = 0;
    // 카운터를 옮긴 판과 진행 readback이다.
    RenderHandle board_;
    ReadbackRing ring_;
    bool overflowReported_ = false;
    bool failureReported_ = false;
};

} // namespace rocks::render
