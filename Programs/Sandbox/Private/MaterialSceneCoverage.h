#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MsaaResolveGpu.h>
#include <Renderer/RendererGpu.h>

// 머티리얼 장면 self-test의 masked coverage 몫이다(Docs/Design/Renderer 31.10절 RS8c1 장면 F).
// 카메라를 마주 본 큰 plane(M_MaskedCoverage — mask = U)을 렌더러 표본 수 1·2·4로 그린 실행을 읽어
// 픽셀 중심 U의 CPU 기대 bit(Renderer/MsaaResolve.h MaskedCoverage)와 대조한다.
// - (a) 2·4표본: 경계 밖 픽셀의 깊이 표본 덮임 bit가 기대 bit와 같고, 경계 픽셀도 허용 집합 안이다.
// - (b) 2·4표본: 색 표본 덮임이 깊이 표본 덮임과 같다(Equal 깊이와 base pass coverage의 결과 —
//   early pass에서 깊이를 쓴 masked는 Equal이라 base coverage만 따로 가려내지는 못한다, 결정 RB3).
// 장면에는 그림자를 만드는 directional과 그림자를 드리우는 plane이 있어 그림자 pass가 먼저 채운
// view 0 View 블록(msaaSampleCount)을 MSAA Forward+ view가 읽는다.
// - (c) 1표본 Forward+, (d) Deferred view(늘 1표본): 경계 밖 픽셀의 덮임이 U ≥ clip과 같다.
// - (e) resolve 색이 CPU 참조와 같고, 기대 bit가 중간인 픽셀은 1표본 실행 색과 다르다.
namespace sandbox {

// 실행 하나(렌더러 표본 수 1·2·4)의 readback이다. 크기는 view bufferSize다.
struct CoverageSceneReadback {
    explicit CoverageSceneReadback(rocks::Allocator& allocator) noexcept
        : u(allocator), color(allocator), depth(allocator), deferredDepth(allocator),
          colorSamples(allocator), depthSamples(allocator) {
    }

    bool present = false;
    // 렌더러에 요청한 표본 수, view들이 받은 표본 수, 장치가 받는 표본 수(SelectMsaaSampleCount)다.
    rocks::uint32 requestedSamples = 1;
    rocks::uint32 forwardSamples = 1;
    rocks::uint32 deferredSamples = 1;
    rocks::uint32 deviceSamples = 1;
    // 장면 깊이가 D32FloatS8Uint인가와 장치가 그 형식을 깊이·SRV로 받는가다(MsaaSceneReadback과
    // 같다).
    bool floatDepth = false;
    bool deviceFloatDepth = false;
    // 그 프레임에 놓인 그림자 view가 있는가다(그림자 pass가 view 0 View 블록을 먼저 채운다).
    bool shadowPlaced = false;
    rocks::IntVec2 size;
    // 픽셀 중심 광선이 plane에 맞은 곳의 U(CPU 참조 — 맞지 않으면 CoverageSceneMissU)다.
    rocks::Array<double> u;
    // Forward+ view: resolve 색(RGBA16Float)·깊이(float)다. Deferred view: 깊이(float)다.
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> deferredDepth;
    // Forward+ MSAA 원본의 unpack(표본 i는 (x · N + i, y)) 색·깊이(R32Float)다. 1표본 실행은 비어
    // 있다.
    rocks::Array<rocks::uint8> colorSamples;
    rocks::Array<rocks::uint8> depthSamples;
};

// 픽셀 중심 광선이 plane에 맞지 않았다는 U 표지다.
inline constexpr double CoverageSceneMissU = -1.0;

// 장면 F 머티리얼(M_MaskedCoverage)의 clip(머티리얼 기본값 — UE OpacityMaskClipValue)과 emissive다.
inline constexpr float CoverageSceneClip = 0.3333f;
inline constexpr float CoverageSceneEmissive[3] = {1.0f, 0.5f, 0.25f};

// 실행 표본 수(31.10절 RS8c1)다.
inline constexpr rocks::uint32 CoverageSceneRunCount = 3;
inline constexpr rocks::uint32 CoverageSceneSampleCounts[CoverageSceneRunCount] = {1, 2, 4};

// 실행 view 순서다(Forward+·Deferred).
inline constexpr rocks::uint32 CoverageSceneForwardView = 0;
inline constexpr rocks::uint32 CoverageSceneDeferredView = 1;
inline constexpr rocks::uint32 CoverageSceneViewCount = 2;

// export 자리 수: Forward+ 색·깊이, Deferred 깊이, unpack 색·깊이다.
inline constexpr rocks::uint32 CoverageSceneExportCount = 5;

// 마지막 프레임 출력을 export한다(Forward+가 MSAA면 색·깊이 원본의 unpack pass도). 실패하면
// false(이유를 출력한다).
bool ExportCoverageSceneFrame(
    rocks::render::RenderGraph& graph, rocks::render::PipelineCache& cache,
    rocks::render::ShaderSet& engineShaders, const rocks::render::MsaaResolveShaders& unpack,
    const rocks::render::RendererSceneOutput& forward,
    const rocks::render::RendererSceneOutput& deferred, const rocks::IntVec2& size,
    rocks::render::RenderHandle (&exported)[CoverageSceneExportCount]) noexcept;

// export를 읽어 out을 채운다(그래프 실행과 WaitIdle 뒤). 실패하면 present 거짓이고 이유를 출력한다.
// handle 회수는 호출자가 한다.
void ReadCoverageSceneFrame(rocks::graphics::Device& device,
                            rocks::render::RenderHandleTable& handles,
                            const rocks::render::RenderHandle (&exported)[CoverageSceneExportCount],
                            CoverageSceneReadback& out) noexcept;

using CoverageSceneCheck = void (*)(bool condition, const char* what) noexcept;

// 세 실행(CoverageSceneSampleCounts 순)을 대조한다(31.10절 RS8c1 (a)–(e)). 장치가 받지 않는 표본
// 수의 실행은 사유를 출력하고 그 실행의 MSAA 단언을 건너뛴다.
void CheckCoverageScene(const char* label,
                        const CoverageSceneReadback (&runs)[CoverageSceneRunCount],
                        CoverageSceneCheck check) noexcept;

} // namespace sandbox
