#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/LayeredClosureLimit.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaGatherHistory.h>
#include <Renderer/RadiaReflectionGpu.h>

// 여러 겹 화소의 closure를 Radia가 읽는 GBuffer 꼴의 표면으로 옮긴다(Docs/Design/LayeredSurface
// 14.2절).
namespace rocks::render {

struct SceneGpuFrame;

// Radia가 읽는 GBuffer 텍스처 셋이다. gbufferD는 clear coat 픽셀이 없는 view에서 null이다.
struct RadiaGBufferSurface {
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferD;
};

// closure마다의 표면이다. count가 0이면 closure마다 구하지 않는 view다.
struct LayeredRadiaSurfaces {
    uint32 count = 0;
    RadiaGBufferSurface closures[LayeredClosureLimit];
};

// 그 표면으로 구한 빛이다. count가 0이면 구하지 않았다. 번호 0은 화면 전체의 것과 같다.
struct LayeredRadiaLighting {
    uint32 count = 0;
    // 간접광(RadiaProbeTargets::gather)이다. 광선 추적 반사만 그린 view(RayScene 9.2.4절)는 모두
    // null이고 화면의 간접광을 함께 쓴다.
    GraphTexture irradiance[LayeredClosureLimit];
    // 추적한 반사 층(RadiaReflectionTargets::layer)이다. 추적하지 않은 view는 모두 null이다.
    GraphTexture reflection[LayeredClosureLimit];
};

// 둘째부터의 closure가 다음 프레임에 넘기는 결과다. 칸 i가 closure i + 1의 것이고, 구하지 않은
// 칸은 null이다.
struct RadiaClosureTargets {
    GraphTexture gather[RadiaClosureHistoryCount];
    RadiaReflectionTargets reflections[RadiaClosureHistoryCount];
};

struct LayeredRadiaSurfaceInputs {
    // 화소 데이터의 단어 배열이다.
    GraphTexture layeredSurface;
    // view의 GBuffer다. gbufferD는 null일 수 있다.
    RadiaGBufferSurface gbuffer;
    // GBuffer의 크기와 그 안의 view 사각형이다.
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
};

// closure마다 구할 개수다. visible은 view에 보이는 머티리얼의 가장 많은 closure 수, limit은 설정
// (RadiaSettings::layeredClosures)이다. 1이면 closure마다 구하지 않는다.
ROCKS_RENDERER_API uint32 LayeredRadiaClosureCount(uint32 visible, uint32 limit) noexcept;

// 사용 예(렌더 lane):
//   LayeredRadiaSurfaces surfaces;
//   (void)layeredRadia.AddPasses(frame, inputs, count, surfaces);
//   ... surfaces.closures[0]으로 probe를 놓고, 나머지로 모으기와 반사를 되풀이한다 ...
class ROCKS_RENDERER_API LayeredRadiaSurfaceGpu {
public:
    explicit LayeredRadiaSurfaceGpu(Allocator& allocator) noexcept;
    LayeredRadiaSurfaceGpu(const LayeredRadiaSurfaceGpu&) = delete;
    LayeredRadiaSurfaceGpu& operator=(const LayeredRadiaSurfaceGpu&) = delete;

    // 엔진 셰이더에서 연다. 오류: 집합에 없으면 NotFound, 할당 실패. 실패하면 닫혀 있다.
    Result<void> Open(ShaderSet& shaders) noexcept;

    void Close() noexcept;

    bool IsOpen() const noexcept {
        return shaders_[1].map != nullptr;
    }

    // 번호 0 … count − 1의 표면을 만든다. 번호 0에서 여러 겹이 아닌 화소는 GBuffer 그대로이고, 그
    // 밖의 번호에서 closure가 없는 화소는 Unlit이다. 오류: 입력이 비었거나 count가 1 …
    // LayeredClosureLimit 밖이면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<void> AddPasses(const SceneGpuFrame& frame, const LayeredRadiaSurfaceInputs& inputs,
                           uint32 count, LayeredRadiaSurfaces& out) const noexcept;

private:
    Allocator* allocator_;
    // GBuffer D가 없는 판과 있는 판이다.
    PostShaderPass shaders_[2];
};

} // namespace rocks::render
