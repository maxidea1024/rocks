#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteSettings;
struct PolyteTessellateInputs;
struct SceneGpuFrame;

// compute로 그리는 변위 표면의 큰 삼각형을 patch로 나누고 줄마다 모은다(Docs/Design/Polyte 13.4절,
// UE NaniteCullRaster.cpp의 AddPass_PatchSplit과 AddPass_Binning). 목록을 만드는 이번 단계의
// cluster마다 한 벌이다. cluster 래스터가 작은 것은 바로 그리고 큰 것은 여기의 대기열에 넣는다.
//
// 사용 예:
//   auto patches = splitter.Begin(frame, settings, inputs);   // 대기열을 비운다
//   ... cluster 래스터가 patches의 버퍼에 큰 patch를 넣는다 ...
//   (void)splitter.AddSplits(frame, inputs, patches.Value(), hzb);
//   ... 줄마다 commands.DispatchIndirect(rowArguments, PolyteShadingGpu::ArgumentOffset(row)) ...
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolytePatchSplitGpu {
public:
    explicit PolytePatchSplitGpu(Allocator& allocator) noexcept;
    PolytePatchSplitGpu(const PolytePatchSplitGpu&) = delete;
    PolytePatchSplitGpu& operator=(const PolytePatchSplitGpu&) = delete;

    // 엔진 셰이더에서 CS 다섯을 연다. 장치나 형식이 wave 32를 고정하지 못하면 열지 않은 채
    // 성공이고, 변위 표면은 PolyteTessellateGpu가 나눈다. 오류: 할당 실패, 집합에 셰이더가
    // 없으면 NotFound.
    Result<void> Open(ShaderSet& shaders) noexcept;

    // 가상 그림자에 그릴 patch도 나눌 수 있게 한다. Open 뒤에 부른다. Open이 열지 않았으면
    // 무동작이고 성공이다. 오류: 할당 실패, 집합에 셰이더가 없으면 NotFound.
    Result<void> OpenVirtualShadows(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.list.map != nullptr;
    }

    bool HasVirtualShadows() const noexcept {
        return shaders_.shadowSplit.map != nullptr;
    }

    // 버퍼를 만들고 카운터와 줄 상태를 지우고 줄마다의 변위 값을 올린다. 고른 cluster나 변위 칸이
    // 없으면 빈 결과다. Post가 따르면(PolyteCullOutput::needsPost) 그 대기열도 만든다. Post는
    // 이것을 부르지 않고 Main의 ForPost를 쓴다. inputs는 PolyteTessellateGpu::AddTessellation의
    // 것과 같다. 오류: 입력이 모자라거나 줄이 2^20개를 넘으면 InvalidArgument,
    // 할당·그래프·파이프라인 오류.
    Result<PolytePatchSplitOutput> Begin(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                         const PolyteTessellateInputs& inputs) const noexcept;

    // 대기열의 patch를 모두 나누고 줄마다 모은다. 화면 밖이나 hzb에 가려진 것은 버린다. hzb는
    // Main이 이전 프레임의, Post가 현재의 furthest 피라미드이고, 가림을 보지 않으면 null이다.
    // Main에서 가려진 것은 patches.occluded에 미룬다. patches는 Begin이나 ForPost가 준 것이다.
    // 대기열이 넘치거나 여섯 번 나눠도 큰 patch는 빠지고, 그 수가 culling의 카운터에 남는다.
    // inputs.virtualShadows가 있으면 화면 대신 창의 그릴 페이지와 겹치는지를 보고, hzb는 막는
    // 물체의 HZB다(VirtualShadowPageBuffers::hzb). 오류: Begin과 같다.
    Result<void> AddSplits(const SceneGpuFrame& frame, const PolyteTessellateInputs& inputs,
                           const PolytePatchSplitOutput& patches,
                           GraphTextureView hzb) const noexcept;

private:
    struct Shaders {
        PostShaderPass arguments;
        PostShaderPass split;
        // split의 가상 그림자 판이다.
        PostShaderPass shadowSplit;
        PostShaderPass count;
        PostShaderPass rows;
        PostShaderPass list;
    };

    Allocator* allocator_;
    Shaders shaders_;
};

} // namespace rocks::render
