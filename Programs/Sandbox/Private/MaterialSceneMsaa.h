#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MsaaResolveGpu.h>
#include <Renderer/RendererGpu.h>

// 머티리얼 장면 self-test의 MSAA 몫이다(Docs/Design/Renderer 31.7절 RS8b (a)–(g), 31.9절 RS8b3).
// 장면 E를 렌더러 표본 수 1과 4로 그린 두 실행의 마지막 프레임을 읽어 대조한다. 대기 프레임에
// AfterDOF 투명 plane 넷과 AfterMotionBlur plane 하나(28.4.2절 RS5c3)를 더한다.
// - (a) MSAA 실행: resolve된 깊이·velocity·색이 unpack한 표본의 CPU 참조(Renderer/MsaaResolve.h)와
//   같다(깊이·velocity bit, 색 상대 1e-3).
// - (b)·(c)·(d) 표본 view z 비로 가린 가장자리 픽셀 수, 내부 픽셀의 1표본 대조, 가장자리의 AA 차이.
// - (e) TAA view의 history가 유한하다. (f) Deferred view는 1표본이다. (g) 프레임 시간을 출력한다.
namespace sandbox {

// 실행 하나(표본 수 1 또는 4)의 readback이다. 크기는 Forward+ view bufferSize다.
struct MsaaSceneReadback {
    explicit MsaaSceneReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), depth(allocator), velocity(allocator), colorSamples(allocator),
          depthSamples(allocator), velocitySamples(allocator), temporalHistory(allocator),
          afterDofColor(allocator), afterDofModulate(allocator), afterMotionBlurColor(allocator),
          beforeAfterMotionBlur(allocator), temporalAfterMotionBlurColor(allocator),
          temporalComposed(allocator), afterMotionBlurPlaneDepth(allocator) {
    }

    bool present = false;
    // 렌더러에 요청한 표본 수와 view들이 받은 표본 수(장치 판정 뒤)다.
    rocks::uint32 requestedSamples = 1;
    rocks::uint32 forwardSamples = 1;
    rocks::uint32 deferredSamples = 1;
    rocks::uint32 temporalSamples = 1;
    // Deferred view 출력에 MSAA 원본이 없었는지다.
    bool deferredWithoutMsaa = false;
    // TAA view가 export 프레임에 이전 history를 읽었는지다(view의 historyReset이 거짓).
    bool temporalFromHistory = false;
    // 장치가 받는 표본 수다(요청을 장면 형식 표본 수 지원으로 낮춘 SelectMsaaSampleCount — 렌더러
    // 판정과 따로 잰다). 이 수가 요청과 같은데 view가 다르면 렌더러가 조용히 낮춘 것이다.
    rocks::uint32 deviceSamples = 1;
    // 장면 깊이가 D32FloatS8Uint인가다(깊이 plane 0을 float로 읽는다).
    bool floatDepth = false;
    // 장치가 D32FloatS8Uint를 깊이 attachment·SRV로 받는가다(받으면 렌더러는 그 형식을 고른다).
    bool deviceFloatDepth = false;
    rocks::IntVec2 size;
    // 1표본 결과: 장면 색(RGBA16Float)·깊이(float)·velocity(RG16Float)다.
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> velocity;
    // MSAA 원본의 unpack(폭 size.x · 표본 수 — 표본 i는 (x · N + i, y)): 색·깊이(R32Float)·
    // velocity다. 1표본 실행은 비어 있다.
    rocks::Array<rocks::uint8> colorSamples;
    rocks::Array<rocks::uint8> depthSamples;
    rocks::Array<rocks::uint8> velocitySamples;
    // TAA view의 새 history 사본(TemporalAAHistoryFormat — RGBA16Float, temporalSize)이다.
    rocks::Array<rocks::uint8> temporalHistory;
    rocks::IntVec2 temporalSize;
    // 분리 반투명(28.4.2절 RS5c3 — 1표본 실행만 읽는다, MSAA 실행은 비어 있다, 모두 RGBA16Float
    // view 크기): Forward+ view의 AfterDOF 분리 색·AfterDOF 투과(Modulate — 그 batch가 없으면
    // 빈 그래프 텍스처라 export가 실패한다)·AfterMotionBlur 분리 색·AfterMotionBlur 합성 앞 장면
    // 색, TAA view의 AfterMotionBlur 분리 색·TAA 뒤 합성 결과다.
    rocks::Array<rocks::uint8> afterDofColor;
    rocks::Array<rocks::uint8> afterDofModulate;
    rocks::Array<rocks::uint8> afterMotionBlurColor;
    rocks::Array<rocks::uint8> beforeAfterMotionBlur;
    rocks::Array<rocks::uint8> temporalAfterMotionBlurColor;
    rocks::Array<rocks::uint8> temporalComposed;
    // AfterMotionBlur plane의 CPU 기하다: 픽셀 중심 광선이 plane에 맞은 곳의 장치 깊이(reversed-Z,
    // 맞지 않으면 0 — 불투명 가림과 무관하다)다.
    rocks::Array<float> afterMotionBlurPlaneDepth;
    // export 프레임 그래프의 TAA 뒤 AfterMotionBlur 합성 pass 수(1표본 TAA view만 — 1)다.
    rocks::uint32 postComposePasses = 0;
    // 조명만·안개·대기 프레임의 평균 시간(ms — 그래프 실행부터 WaitIdle까지)이다.
    double litFrameMs = 0.0;
    double skyFogFrameMs = 0.0;
};

// MSAA 실행의 렌더러 표본 수다(31.9절 RS8b3).
inline constexpr rocks::uint32 MsaaSceneSampleCount = 4;

// readback byte 배열에서 값 하나를 읽는다(little-endian): half 원소 index의 bit·float 값, float
// 원소 index, RGBA16Float texel의 색이다(장면 F coverage 대조도 쓴다).
rocks::uint16 MsaaSceneHalfBits(const rocks::Array<rocks::uint8>& bytes,
                                rocks::usize index) noexcept;
float MsaaSceneHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept;
float MsaaSceneFloat(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept;
rocks::LinearColor MsaaSceneColor(const rocks::Array<rocks::uint8>& bytes,
                                  rocks::usize texel) noexcept;

// export 자리 수: 1표본 색·깊이·velocity, unpack 색·깊이·velocity, TAA history 사본, 분리 반투명
// 여섯(1표본 실행만 — MsaaSceneReadback 순)이다.
inline constexpr rocks::uint32 MsaaSceneExportCount = 13;

// 실행 view 순서다(Forward+ 대조·Deferred·Forward+ TAA).
inline constexpr rocks::uint32 MsaaSceneForwardView = 0;
inline constexpr rocks::uint32 MsaaSceneDeferredView = 1;
inline constexpr rocks::uint32 MsaaSceneTemporalView = 2;
inline constexpr rocks::uint32 MsaaSceneViewCount = 3;

// export 프레임의 출력(Forward+ view·TAA view)을 export한다: 1표본 결과 셋, Forward+ view가
// MSAA면 원본 셋의 unpack pass, TAA history의 복사 pass 사본이다. historyCopied는 복사 기록 결과
// 자리(그래프 arena — graph.Execute 뒤 같은 그래프 수명 안에서 읽는다)다. 실패하면 false(이유를
// 출력한다 — 그래프 오류는 graph.LastError).
bool ExportMsaaSceneFrame(rocks::render::RenderGraph& graph, rocks::render::PipelineCache& cache,
                          rocks::render::ShaderSet& engineShaders,
                          const rocks::render::MsaaResolveShaders& unpack,
                          const rocks::render::RendererSceneOutput& forward,
                          const rocks::render::RendererSceneOutput& temporal,
                          const rocks::IntVec2& size, rocks::graphics::Backend backend,
                          rocks::render::RenderHandle (&exported)[MsaaSceneExportCount],
                          bool*& historyCopied) noexcept;

// export를 읽어 out을 채운다(그래프 실행과 WaitIdle 뒤). 실패하면 present 거짓이고 이유를
// 출력한다. handle 회수는 호출자가 한다.
void ReadMsaaSceneFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                        const rocks::render::RenderHandle (&exported)[MsaaSceneExportCount],
                        MsaaSceneReadback& out) noexcept;

using MsaaSceneCheck = void (*)(bool condition, const char* what) noexcept;

// 1표본 실행과 4표본 실행을 대조한다(31.9절 RS8b3 (a)–(g)). msaa 실행이 4표본을 받지 못했으면
// 사유를 출력하고 (f) 밖은 건너뛴다.
void CheckMsaaScene(const char* label, const MsaaSceneReadback& single,
                    const MsaaSceneReadback& msaa, MsaaSceneCheck check) noexcept;

} // namespace sandbox
