#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteBinding;
struct PolyteCullOutput;
struct SceneGpuFrame;

struct PolyteMaterialClusterInputs {
    const PolyteCullOutput* culled = nullptr;
    const PolyteBinding* meshes = nullptr;
    // 섹션 상태 표(R32Uint)다.
    GraphBufferView sections;
    // 래스터의 간접 인자다(PolyteRasterGpu::AddRaster의 결과). 이번 단계에 더해진 cluster 수가
    // 들어 있다.
    GraphBuffer rasterArguments;
    // 쓰는 bin 번호의 끝(가장 큰 번호 + 1)이다. 0이면 넣을 것이 없다.
    uint32 binLimit = 0;
};

// bin마다의 cluster 목록이다. 만든 그래프에서만 쓴다. 배치는 Shared/PolyteShadingLayout.h의 bin
// 상태이고, 그 뒤에 목록이 이어진다.
struct PolyteMaterialClusterOutput {
    GraphBuffer bins;
    // bin마다 DrawIndirectArguments 하나다(PolyteShadingGpu::ArgumentOffset).
    GraphBuffer arguments;

    bool IsEmpty() const noexcept {
        return bins.IsNull();
    }
};

// 머티리얼 셰이더가 깊이를 정하는 섹션을 그릴 수 있게, 이번 단계에 고른 cluster를 셰이딩 bin마다의
// 목록으로 나눈다(Docs/Design/Polyte 5.7절, UE NaniteRasterBinning). Main과 Post마다 한 번 부른다.
//
// 사용 예:
//   auto clusters = binning.AddClusters(frame, inputs);
//   ... bin마다 commands.DrawIndirect(arguments, PolyteShadingGpu::ArgumentOffset(bin)) ...
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteMaterialClusterGpu {
public:
    explicit PolyteMaterialClusterGpu(Allocator& allocator) noexcept;
    PolyteMaterialClusterGpu(const PolyteMaterialClusterGpu&) = delete;
    PolyteMaterialClusterGpu& operator=(const PolyteMaterialClusterGpu&) = delete;

    // 엔진 셰이더에서 CS 셋을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.list.map != nullptr;
    }

    // 고른 cluster나 bin이 없으면 빈 결과다. 목록이 넘치면 뒤의 cluster가 빠지고, 필요한 수가
    // culling의 카운터에 남는다. 오류: 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인
    // 오류.
    Result<PolyteMaterialClusterOutput>
    AddClusters(const SceneGpuFrame& frame,
                const PolyteMaterialClusterInputs& inputs) const noexcept;

private:
    struct Shaders {
        PostShaderPass count;
        PostShaderPass arguments;
        PostShaderPass list;
    };

    Allocator* allocator_;
    Shaders shaders_;
};

} // namespace rocks::render
