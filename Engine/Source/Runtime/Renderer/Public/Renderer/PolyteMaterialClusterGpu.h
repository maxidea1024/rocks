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
    // 이번 단계의 cluster 수가 든 간접 인자다(PolyteRasterGpu::AddRaster나
    // PolyteRasterArgsGpu::AddArguments의 결과).
    GraphBuffer rasterArguments;
    // 쓰는 bin 번호의 끝(가장 큰 번호 + 1)이다. 0이면 넣을 것이 없다. columns가 0일 때만 본다.
    uint32 binLimit = 0;
    // 0이 아니면 모든 보이는 섹션을 view마다 columns칸으로 나눈다(5.8.1절 — 깊이만 그리는 view).
    // 줄 번호는 view * columns + 칸이고, 고정 기능 섹션은 칸 0, 머티리얼이 깊이를 정하는 섹션은
    // binRemap(R32Uint, 셰이딩 bin 번호마다 하나)의 칸에 든다.
    uint32 columns = 0;
    uint32 viewCount = 0;
    GraphBufferView binRemap;
    // columns와 함께 쓴다. 고정 기능 섹션도 binRemap의 칸에 넣는다(5.8.4절).
    bool everyBin = false;
    // columns와 함께 쓴다. 모든 view가 줄을 함께 쓴다: 줄 번호가 칸 번호이고 viewCount는 보지
    // 않는다 (Docs/Design/VirtualShadows 5.4절).
    bool sharedRows = false;
    // columns와 함께 쓴다. voxel을 가진 메시가 있다(10.6.5절). view의 마지막 칸이 voxel이고
    // columns는 그 칸을 넣은 수다(2 이상). everyBin이면 voxel도 자기 bin의 칸에 든다.
    bool voxels = false;
    // 변위 섹션을 삼각형 묶음으로 나눠 뒤쪽 줄에 넣는다(13.7.1절): columns가 0이면 binLimit + bin,
    // 아니면 columns + 칸이다. 그 줄의 인자는 그리기가 아니라 dispatch다. columns와 함께 쓰려면
    // sharedRows여야 하고 everyBin이 아니어야 한다.
    bool computeDisplaced = false;
};

// 나눈 결과를 다시 읽는 pass의 입력이다(PolyteTessellateGpu::AddStatistics).
struct PolyteTessellationReplay;

// 변위 표면을 나눈 작은 삼각형이다(9.4절 — PolyteTessellateGpu). 만든 그래프에서만 쓴다.
struct PolyteTessellationOutput {
    // 카운터, 줄 상태, patch와 작은 삼각형의 목록이다(Shared/PolyteTessellationLayout.h).
    GraphBuffer tessellation;
    // 줄마다 DrawIndirectArguments 하나다. 줄의 배치는 cluster 목록과 같다.
    GraphBuffer arguments;
    // 줄마다의 변위 값(RGBA32Float)이다.
    GraphBufferView displacement;
    // patch의 나누기 표다(PolyteBinding::patchTable).
    GraphBufferView patchTable;
    // 설정이 통계를 켰을 때만 있다.
    const PolyteTessellationReplay* replay = nullptr;

    bool IsEmpty() const noexcept {
        return tessellation.IsNull();
    }
};

// compute로 그릴 큰 변위 patch다(13.4절 — PolytePatchSplitGpu). 만든 그래프에서만 쓴다.
struct PolytePatchSplitOutput {
    // 카운터, 대기열, 완성 patch, 줄마다의 목록이다(Shared/PolyteMaterialRasterLayout.h).
    GraphBuffer patches;
    // 줄마다 DispatchIndirectArguments 하나다(간격은 PolyteShadingGpu::ArgumentOffset). 뒤의 것은
    // 채우는 pass가 쓰는 view(R32Uint)다.
    GraphBuffer rowArguments;
    GraphBufferView rowArgumentsWrite;
    // Main만 있다. 지난 HZB에 가려진 patch가 들어가고, Post가 patches로 쓴다(ForPost).
    GraphBuffer occluded;
    // 줄마다의 변위 값(RGBA32Float)과 patch의 나누기 표(PolyteBinding::patchTable)다.
    GraphBufferView displacement;
    GraphBufferView patchTable;

    bool IsEmpty() const noexcept {
        return patches.IsNull();
    }

    // Post가 쓸 것이다. 대기열은 Main이 미룬 patch로 시작하고 나머지 버퍼는 다시 쓴다.
    PolytePatchSplitOutput ForPost() const noexcept {
        PolytePatchSplitOutput post = *this;
        post.patches = occluded;
        post.occluded = GraphBuffer();
        return post;
    }
};

// 머티리얼 래스터의 단계다. Patches는 변위를 compute로 그릴 때만 있다(13.4절): Clusters가 작은
// 삼각형을 그리며 큰 patch를 대기열에 넣고, 그것을 나눈 뒤 Patches가 그린다.
enum class PolyteMaterialRasterStage : uint8 {
    Clusters,
    Patches,
};

// 줄(메인 view는 bin)마다의 cluster 목록이다. 만든 그래프에서만 쓴다. 배치는
// Shared/PolyteShadingLayout.h의 bin 상태이고, 줄 하나를 더 둔 뒤에 목록이 이어진다.
struct PolyteMaterialClusterOutput {
    GraphBuffer bins;
    // 줄마다 DrawIndirectArguments 하나다(PolyteShadingGpu::ArgumentOffset).
    GraphBuffer arguments;
    // 변위 섹션은 cluster 목록에 들지 않고 여기에 든다. 변위 머티리얼이 없거나 compute로 그리면
    // 비었다.
    PolyteTessellationOutput displaced;
    // compute로 그리는 변위 섹션의 첫 줄이다. 여기에 bin 번호(칸을 나누면 칸 번호)를 더한다. 0이면
    // compute로 그리지 않는다.
    uint32 computeRows = 0;
    PolytePatchSplitOutput patches;

    bool IsEmpty() const noexcept {
        return bins.IsNull();
    }
};

// 셰이더마다 간접 그리기 하나로 그릴 수 있게, 이번 단계에 고른 cluster를 목록으로 나눈다
// (Docs/Design/Polyte 5.7절과 5.8.1절, UE NaniteRasterBinning). Main과 Post마다 한 번 부른다.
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

    // 고른 cluster나 줄이 없으면 빈 결과다. 목록이 넘치면 뒤의 cluster가 빠지고, 필요한 수가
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
