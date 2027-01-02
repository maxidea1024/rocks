#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <ModuleLoader/ModuleLoader.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <RendererShaders/OpticalFlowShaderParameters.h>
#include <RendererShaders/OpticalFlowShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include <SandboxShaderParameters.shaderparams.h>

// Sandbox 셰이더다(Docs/Design/ShaderSystem 16.1절 SSD19·SH2f). 원문은 Programs/Sandbox/Shaders이고
// /Plugin/Sandbox로 mount한다(엔진 셰이더가 아니므로 Engine/Shaders에 두지 않는다). 셰이더 타입은
// self-test 호스트만 등록하고 쿠킹하지 않는다(엔진 실행은 등록하지 않는다 — SSD48).
// 등록부·공급자·장치별 집합은 엔진 호스트 공용 경로(Docs/Design/RenderBase 9.12절)를 쓴다: 이 실행
// 파일이 엔진 셰이더 호스트(EngineShaderHost)에 Sandbox 타입과 원문 디렉터리를 넣어 서비스로
// 올리고, 엔진 셰이더 타입은 RenderBase 모듈이, 공급자는 Release 밖에서 링크한
// DevelopmentShaderProvider 모듈이 Startup에서 넣는다. Release 실행 파일에는 공급자가 없으므로
// 셰이더 집합을 열지 못한다(UnsupportedCapability — 그리기 self-test는 NOT RUN).
//
// 사용 예(self-test):
//   auto pipeline = shaders::CreateGraphicsPipeline(device, shaders::SampleVS, shaders::SamplePS,
//   desc);
namespace sandbox::shaders {

using rocks::StringView;
using rocks::uint32;
using rocks::shader::ShaderTypeDesc;

// Sandbox 셰이더 타입 기술이다(이름 "Sandbox<이름>", 소속 EnginePlugin, 원문
// /Plugin/Sandbox/<파일>).
constexpr ShaderTypeDesc SandboxType(StringView name, StringView path, StringView entry,
                                     uint32 stage) noexcept {
    return rocks::shader::MakeShaderTypeDesc(
        rocks::shader::ShaderTypeName{name, rocks::shader::ShaderTypeNameHash(name)}, path, entry,
        stage, rocks::shader::ShaderTypeOwner::EnginePlugin);
}

// 거르기 함수다(형식 상한 — ShaderSystem 7.2절 4항): VS·PS storage block을 받는 형식, render
// target 8개를 받는 형식.
constexpr bool NoGraphicsStorageBlocks(rocks::shader::VertexInputTypeId, uint32,
                                       const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.backend != rocks::shader::ShaderBackend::OpenGL;
}

constexpr bool EightRenderTargets(rocks::shader::VertexInputTypeId, uint32,
                                  const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.limits.renderTargets >= 8;
}

// dual-source 블렌드 형식에서만 컴파일하는 타입이다(형식 사실 dualSourceBlending — Renderer 32.12절
// RS9d1, GLES31_ANDROID는 거짓).
constexpr bool DualSourceBlending(rocks::shader::VertexInputTypeId, uint32,
                                  const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.dualSourceBlending;
}

// D3D12 형식에서만 컴파일하는 타입이다(상수 버퍼 14개 — D3D12 형식 정의 상한, root 예산 시험).
constexpr bool D3D12Only(rocks::shader::VertexInputTypeId, uint32,
                         const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.backend == rocks::shader::ShaderBackend::D3D12;
}

// 64 bit storage image를 쓰는 타입이다(D3D12·Vulkan 형식 — ShaderSystem 7.2절 개정 93).
constexpr bool Image64Formats(rocks::shader::VertexInputTypeId, uint32,
                              const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.backend == rocks::shader::ShaderBackend::D3D12 ||
           format.backend == rocks::shader::ShaderBackend::Vulkan;
}

constexpr ShaderTypeDesc Filtered(ShaderTypeDesc desc,
                                  rocks::shader::ShaderShouldCompileFunction filter) noexcept {
    desc.shouldCompile = filter;
    return desc;
}

// 요구 기능을 적은 타입이다(런타임 확인 기능 — 장치에 없으면 셰이더 생성이 Unsupported).
constexpr ShaderTypeDesc Requiring(ShaderTypeDesc desc, uint32 features) noexcept {
    desc.requiredFeatures |= features;
    return desc;
}

// 개발 전용 타입이다(Development 공급자만 만든다 — PS면 진단 버퍼가 붙는다).
constexpr ShaderTypeDesc DevelopmentOnly(ShaderTypeDesc desc) noexcept {
    desc.flags |= rocks::shader::ShaderTypeDevelopmentOnly;
    return desc;
}

#define SANDBOX_VERTEX(Variable, File, Entry)                                                      \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable = SandboxType(                       \
        "Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry, ::rocks::shader::ShaderStageVertex);
#define SANDBOX_PIXEL(Variable, File, Entry)                                                       \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable = SandboxType(                       \
        "Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry, ::rocks::shader::ShaderStagePixel);
#define SANDBOX_COMPUTE(Variable, File, Entry)                                                     \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable = SandboxType(                       \
        "Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry, ::rocks::shader::ShaderStageCompute);

#define SANDBOX_VERTEX_IF(Variable, File, Entry, Filter)                                           \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Filtered(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,                  \
                             ::rocks::shader::ShaderStageVertex),                                  \
                 Filter);
#define SANDBOX_PIXEL_IF(Variable, File, Entry, Filter)                                            \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Filtered(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,                  \
                             ::rocks::shader::ShaderStagePixel),                                   \
                 Filter);
#define SANDBOX_PIXEL_REQUIRES(Variable, File, Entry, Features)                                    \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Requiring(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,                 \
                              ::rocks::shader::ShaderStagePixel),                                  \
                  Features);
#define SANDBOX_PIXEL_REQUIRES_IF(Variable, File, Entry, Features, Filter)                         \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Filtered(Requiring(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,        \
                                       ::rocks::shader::ShaderStagePixel),                         \
                           Features),                                                              \
                 Filter);
#define SANDBOX_COMPUTE_IF(Variable, File, Entry, Filter)                                          \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Filtered(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,                  \
                             ::rocks::shader::ShaderStageCompute),                                 \
                 Filter);
#define SANDBOX_COMPUTE_REQUIRES(Variable, File, Entry, Features)                                  \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        Requiring(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,                 \
                              ::rocks::shader::ShaderStageCompute),                                \
                  Features);
#define SANDBOX_PIXEL_DEV_IF(Variable, File, Entry, Filter)                                        \
    inline constexpr ::rocks::shader::ShaderTypeDesc Variable =                                    \
        DevelopmentOnly(Filtered(SandboxType("Sandbox" #Variable, "/Plugin/Sandbox/" File, Entry,  \
                                             ::rocks::shader::ShaderStagePixel),                   \
                                 Filter));

#include "SandboxShaderTypes.inl"

#undef SANDBOX_VERTEX
#undef SANDBOX_PIXEL
#undef SANDBOX_COMPUTE
#undef SANDBOX_VERTEX_IF
#undef SANDBOX_PIXEL_IF
#undef SANDBOX_PIXEL_DEV_IF
#undef SANDBOX_PIXEL_REQUIRES
#undef SANDBOX_PIXEL_REQUIRES_IF
#undef SANDBOX_COMPUTE_IF
#undef SANDBOX_COMPUTE_REQUIRES

// 생성 셰이더 파라미터 구조체 self-test 타입이다(Docs/Design/ShaderSystem 16.2절 SSD58 3). 두
// 단계가 같은 원문을 include하므로 둘 다 표를 가진다(VS에는 쓰는 버퍼가 없어 대조하지 않는다).
inline constexpr rocks::shader::ShaderParameterLayout GeneratedParameterLayouts[] = {
    rocks::shader::ShaderParameterLayoutOf<GeneratedProbeParameters>(),
    rocks::shader::ShaderParameterLayoutOf<GeneratedProbeDraw>()};

constexpr ShaderTypeDesc WithGeneratedLayouts(ShaderTypeDesc desc) noexcept {
    desc.parameterLayouts = GeneratedParameterLayouts;
    return desc;
}

inline constexpr ShaderTypeDesc GeneratedParametersVS = WithGeneratedLayouts(
    SandboxType("SandboxGeneratedParametersVS", "/Plugin/Sandbox/GeneratedParameters.rsf",
                "GeneratedParametersVS", rocks::shader::ShaderStageVertex));
inline constexpr ShaderTypeDesc GeneratedParametersPS = WithGeneratedLayouts(
    SandboxType("SandboxGeneratedParametersPS", "/Plugin/Sandbox/GeneratedParameters.rsf",
                "GeneratedParametersPS", rocks::shader::ShaderStagePixel));

// 생성 구조체 자원 멤버 self-test 타입이다(Docs/Design/ShaderSystem 16.2절 SSD66 4).
inline constexpr rocks::shader::ShaderParameterLayout GeneratedResourceLayouts[] = {
    rocks::shader::ShaderParameterLayoutOf<GeneratedResourceParameters>()};

constexpr ShaderTypeDesc WithGeneratedResourceLayouts(ShaderTypeDesc desc) noexcept {
    desc.parameterLayouts = GeneratedResourceLayouts;
    return desc;
}

inline constexpr ShaderTypeDesc GeneratedResourcesVS = WithGeneratedResourceLayouts(
    SandboxType("SandboxGeneratedResourcesVS", "/Plugin/Sandbox/GeneratedResources.rsf",
                "GeneratedResourcesVS", rocks::shader::ShaderStageVertex));
inline constexpr ShaderTypeDesc GeneratedResourcesPS = WithGeneratedResourceLayouts(
    SandboxType("SandboxGeneratedResourcesPS", "/Plugin/Sandbox/GeneratedResources.rsf",
                "GeneratedResourcesPS", rocks::shader::ShaderStagePixel));

// 엔진 셰이더 SL0 probe 타입이다(Docs/Design/EngineShaders 7.6절, 결정 SLD19). 원문은
// Programs/Sandbox/EngineShaderTests를 /Plugin/EngineShaderTests로 mount한 시험 루트이고 쿠킹하지
// 않는다. 그리기별 상수는 ProbeConstants(96 byte — Common/ProbeCommon.rsh)다.
inline constexpr rocks::shader::ShaderParameterMember ProbeConstantMembers[] = {
    {"control", rocks::shader::ShaderParameterType::Uint4, 0, 0},
    {"parameters", rocks::shader::ShaderParameterType::Float4, 16, 0},
    {"values", rocks::shader::ShaderParameterType::Float4x4, 32, 0}};
inline constexpr rocks::uint32 ProbeConstantBytes = 96;
inline constexpr rocks::shader::ShaderParameterLayout ProbeConstantLayouts[] = {
    {"ProbeConstants", true, ProbeConstantBytes, ProbeConstantMembers}};
// Lighting/DirectLighting.rsh처럼 View 상수의 선언이 있어야 하는 원문을 include하는 probe의 것이다.
// probe가 그 값을 읽지 않으므로 묶을 것은 ProbeConstants뿐이다.
inline constexpr rocks::shader::ShaderParameterLayout ProbeViewLayouts[] = {
    {"ProbeConstants", true, ProbeConstantBytes, ProbeConstantMembers},
    rocks::shader::ShaderParameterLayoutOf<rocks::render::ViewConstants>()};

constexpr ShaderTypeDesc EngineShaderProbeType(StringView name, StringView path,
                                               StringView entry) noexcept {
    ShaderTypeDesc desc = rocks::shader::MakeShaderTypeDesc(
        rocks::shader::ShaderTypeName{name, rocks::shader::ShaderTypeNameHash(name)}, path, entry,
        rocks::shader::ShaderStagePixel, rocks::shader::ShaderTypeOwner::EnginePlugin);
    desc.parameterLayouts = ProbeConstantLayouts;
    return desc;
}

inline constexpr ShaderTypeDesc MathFloatProbe =
    EngineShaderProbeType("EngineShaderMathFloatProbe",
                          "/Plugin/EngineShaderTests/Math/MathProbes.rsf", "MathFloatProbePixel");
inline constexpr ShaderTypeDesc MathUintProbe =
    EngineShaderProbeType("EngineShaderMathUintProbe",
                          "/Plugin/EngineShaderTests/Math/MathProbes.rsf", "MathUintProbePixel");
inline constexpr ShaderTypeDesc ColorFloatProbe = EngineShaderProbeType(
    "EngineShaderColorFloatProbe", "/Plugin/EngineShaderTests/Color/ColorProbes.rsf",
    "ColorFloatProbePixel");
inline constexpr ShaderTypeDesc ShadingFloatProbe = EngineShaderProbeType(
    "EngineShaderShadingFloatProbe", "/Plugin/EngineShaderTests/Shading/ShadingTestKernels.rsf",
    "ShadingFloatProbePixel");

// 엔진 셰이더 SL1 probe 타입이다(Docs/Design/EngineShaders 14.6절 2항). CS 셋과 그룹 연산
// CS(퍼뮤테이션 PROBE_GROUP_SIZE 64·256·100 스레드 × PROBE_FORCE_GROUPSHARED), 텍스처를 읽는
// 유틸리티 PS 하나다.
constexpr ShaderTypeDesc EngineShaderComputeProbeType(
    StringView name, StringView entry,
    StringView path = "/Plugin/EngineShaderTests/Common/ComputeProbes.rsf") noexcept {
    ShaderTypeDesc desc = rocks::shader::MakeShaderTypeDesc(
        rocks::shader::ShaderTypeName{name, rocks::shader::ShaderTypeNameHash(name)}, path, entry,
        rocks::shader::ShaderStageCompute, rocks::shader::ShaderTypeOwner::EnginePlugin);
    desc.parameterLayouts = ProbeConstantLayouts;
    return desc;
}

inline constexpr ShaderTypeDesc ComputeDispatchProbe =
    EngineShaderComputeProbeType("EngineShaderComputeDispatchProbe", "ComputeDispatchProbe");
inline constexpr ShaderTypeDesc WrappedDispatchProbe =
    EngineShaderComputeProbeType("EngineShaderWrappedDispatchProbe", "WrappedDispatchProbe");
inline constexpr ShaderTypeDesc WriteDispatchArgumentsProbe = EngineShaderComputeProbeType(
    "EngineShaderWriteDispatchArgumentsProbe", "WriteDispatchArgumentsProbe");

// 다층 표면 화소 데이터 왕복 probe다(Docs/Design/LayeredSurface 8.1절 LS2a).
inline constexpr ShaderTypeDesc LayeredSurfaceProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredSurfaceProbe", "LayeredSurfaceProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredSurfaceProbes.rsf");
inline constexpr ShaderTypeDesc LayeredOperatorProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredOperatorProbe", "LayeredOperatorProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredOperatorProbes.rsf");
inline constexpr ShaderTypeDesc LayeredConversionProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredConversionProbe", "LayeredConversionProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredConversionProbes.rsf");
inline constexpr ShaderTypeDesc LayeredClosureProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredClosureProbe", "LayeredClosureProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredClosureProbes.rsf");
inline constexpr ShaderTypeDesc LayeredExportProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredExportProbe", "LayeredExportProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredExportProbes.rsf");
inline constexpr ShaderTypeDesc LayeredDecalProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredDecalProbe", "LayeredDecalProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredDecalProbes.rsf");
inline constexpr ShaderTypeDesc LayeredScatterProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredScatterProbe", "LayeredScatterProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredScatterProbes.rsf");
inline constexpr ShaderTypeDesc PathTracingGlassProbe = EngineShaderComputeProbeType(
    "EngineShaderPathTracingGlassProbe", "PathTracingGlassProbe",
    "/Plugin/EngineShaderTests/PathTracing/PathTracingGlassProbes.rsf");
// 경로 추적이 셰이딩 모델마다 방향을 고르는 분포다(Docs/Design/RayScene 12.8절). 경로 추적이 도는
// 형식만 컴파일한다.
inline constexpr ShaderTypeDesc PathTracingModelProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingModelProbe", "PathTracingModelProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingModelProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    desc.parameterLayouts = ProbeViewLayouts;
    return desc;
}();
// 경로 추적이 표면 아래를 걷는 계산이다. 평면 둘을 장면 대신 쓴다.
inline constexpr ShaderTypeDesc PathTracingWalkProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingWalkProbe", "PathTracingWalkProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingWalkProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    return desc;
}();
// 경로 추적이 안개와 대기를 걷는 계산이다(Docs/Design/RayScene 13.6절).
inline constexpr ShaderTypeDesc PathTracingVolumeProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingVolumeProbe", "PathTracingVolumeProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingVolumeProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    return desc;
}();
// 경로 추적이 이질 볼륨의 격자를 걷는 계산이다(Docs/Design/RayScene 13.8절).
inline constexpr ShaderTypeDesc PathTracingVoxelGridProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingVoxelGridProbe", "PathTracingVoxelGridProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingVoxelGridProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    return desc;
}();

// 경로 추적이 구름을 걷는 계산을 잘게 나눈 적분과 견준다(RayScene 13.9절).
inline constexpr ShaderTypeDesc PathTracingCloudProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingCloudProbe", "PathTracingCloudProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingCloudProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    return desc;
}();

// 변위 tessellation의 격자와 변위 식을 CPU 기준과 견준다(Polyte 9.9절).
inline constexpr ShaderTypeDesc PolyteTessellationProbe =
    EngineShaderComputeProbeType("EngineShaderPolyteTessellationProbe", "PolyteTessellationProbe",
                                 "/Plugin/EngineShaderTests/Polyte/PolyteTessellationProbes.rsf");

// 경로 추적이 광선 위에서 국소 광원을 고르는 계산이다(RayScene 13.10·13.11절).
inline constexpr ShaderTypeDesc PathTracingSegmentProbe = [] {
    ShaderTypeDesc desc = EngineShaderComputeProbeType(
        "EngineShaderPathTracingSegmentProbe", "PathTracingSegmentProbe",
        "/Plugin/EngineShaderTests/PathTracing/PathTracingSegmentProbes.rsf");
    desc.requiredFeatures |= rocks::shader::ShaderFeatureRayQuery;
    desc.parameterLayouts = ProbeViewLayouts;
    return desc;
}();
inline constexpr ShaderTypeDesc LayeredRoughRefractionProbe = EngineShaderComputeProbeType(
    "EngineShaderLayeredRoughRefractionProbe", "LayeredRoughRefractionProbe",
    "/Plugin/EngineShaderTests/Layered/LayeredRoughRefractionProbes.rsf");
inline constexpr ShaderTypeDesc LayeredGlintPackingProbe =
    EngineShaderComputeProbeType("EngineShaderLayeredGlintPackingProbe", "LayeredGlintPackingProbe",
                                 "/Plugin/EngineShaderTests/Layered/LayeredGlintProbes.rsf");
inline constexpr ShaderTypeDesc LayeredGlintDistributionProbe = EngineShaderComputeProbeType(
    "EngineShaderLayeredGlintDistributionProbe", "LayeredGlintDistributionProbe",
    "/Plugin/EngineShaderTests/Layered/LayeredGlintProbes.rsf");
inline constexpr ShaderTypeDesc LayeredSpecularProfilePackingProbe = EngineShaderComputeProbeType(
    "EngineShaderLayeredSpecularProfilePackingProbe", "LayeredSpecularProfilePackingProbe",
    "/Plugin/EngineShaderTests/Layered/LayeredSpecularProfileProbes.rsf");
inline constexpr ShaderTypeDesc LayeredSpecularProfileLookupProbe = EngineShaderComputeProbeType(
    "EngineShaderLayeredSpecularProfileLookupProbe", "LayeredSpecularProfileLookupProbe",
    "/Plugin/EngineShaderTests/Layered/LayeredSpecularProfileProbes.rsf");

// sprite 입자의 기저·모서리 식 probe다(Docs/Design/Renderer 53.13절 FU13a).
inline constexpr ShaderTypeDesc ParticleSpriteProbe =
    EngineShaderComputeProbeType("EngineShaderParticleSpriteProbe", "ParticleSpriteProbe",
                                 "/Plugin/EngineShaderTests/Particles/ParticleSpriteProbes.rsf");
// ribbon 입자의 위치·축·법선 식 probe다(Docs/Design/Renderer 53.13b절 FU13b).
inline constexpr ShaderTypeDesc ParticleRibbonProbe =
    EngineShaderComputeProbeType("EngineShaderParticleRibbonProbe", "ParticleRibbonProbe",
                                 "/Plugin/EngineShaderTests/Particles/ParticleRibbonProbes.rsf");
// mesh 입자의 변환 식(Docs/Design/Renderer 53.13c절 6 FU13c)이다.
inline constexpr ShaderTypeDesc ParticleMeshProbe =
    EngineShaderComputeProbeType("EngineShaderParticleMeshProbe", "ParticleMeshProbe",
                                 "/Plugin/EngineShaderTests/Particles/ParticleMeshProbes.rsf");
// temporal super resolution의 순수 함수(Docs/Design/Renderer 54.2절 11항 TS2)다.
inline constexpr ShaderTypeDesc SuperResolutionProbe =
    EngineShaderComputeProbeType("EngineShaderSuperResolutionProbe", "SuperResolutionProbe",
                                 "/Plugin/EngineShaderTests/PostProcess/SuperResolutionProbes.rsf");

// groupshared 경로를 강제한 optical flow 검색(Docs/Design/Renderer 57.5절 FG1b)이다. 파라미터는
// 엔진 CS OpticalFlowSearchCompute와 같고, 같은 형식에서만 컴파일한다.
constexpr bool OpticalFlowBackends(rocks::shader::VertexInputTypeId, uint32,
                                   const rocks::shader::ShaderFormatFacts& format) noexcept {
    return format.backend == rocks::shader::ShaderBackend::D3D12 ||
           format.backend == rocks::shader::ShaderBackend::Vulkan;
}

inline constexpr rocks::shader::ShaderParameterLayout OpticalFlowSearchLayouts[] = {
    rocks::shader::ShaderParameterLayoutOf<rocks::render::OpticalFlowConstants>(),
    rocks::shader::ShaderParameterLayoutOf<rocks::render::OpticalFlowSearchParameters>()};

constexpr ShaderTypeDesc MakeOpticalFlowSearchProbe() noexcept {
    ShaderTypeDesc desc =
        EngineShaderComputeProbeType("EngineShaderOpticalFlowSearchProbe", "OpticalFlowSearchProbe",
                                     "/Plugin/EngineShaderTests/PostProcess/OpticalFlowProbes.rsf");
    desc.requiredFeatures = rocks::shader::ShaderFeatureCompute;
    desc.shouldCompile = &OpticalFlowBackends;
    desc.parameterLayouts = OpticalFlowSearchLayouts;
    return desc;
}

inline constexpr ShaderTypeDesc OpticalFlowSearchProbe = MakeOpticalFlowSearchProbe();

// 그룹 연산 probe의 그룹 스레드 수(PROBE_GROUP_SIZE 값 순서)다.
inline constexpr rocks::uint32 GroupOperationProbeSizes[] = {64, 256, 100};
inline constexpr rocks::uint32 GroupOperationProbeSizeCount = 3;
inline constexpr StringView GroupOperationProbeSizeNames[] = {"Threads64", "Threads256",
                                                              "Threads100"};
inline constexpr rocks::shader::ShaderPermutationDimension GroupOperationProbeDimensions[] = {
    rocks::shader::ShaderPermutationDimension::Enum("PROBE_GROUP_SIZE",
                                                    GroupOperationProbeSizeNames),
    rocks::shader::ShaderPermutationDimension::Bool("PROBE_FORCE_GROUPSHARED")};

// 퍼뮤테이션 ID다(크기가 낮은 자리).
constexpr rocks::uint32 GroupOperationProbePermutation(rocks::uint32 size,
                                                       bool forceGroupshared) noexcept {
    return size + GroupOperationProbeSizeCount * (forceGroupshared ? 1u : 0u);
}

constexpr ShaderTypeDesc MakeGroupOperationsProbe() noexcept {
    ShaderTypeDesc desc =
        EngineShaderComputeProbeType("EngineShaderGroupOperationsProbe", "GroupOperationsProbe");
    desc.permutation.dimensions = GroupOperationProbeDimensions;
    return desc;
}

inline constexpr ShaderTypeDesc GroupOperationsProbe = MakeGroupOperationsProbe();

// 웨이브 안에서 일을 나누는 함수(Docs/Design/Polyte 13.6절)의 probe다. 웨이브 크기를 32로 고정한다.
inline constexpr ShaderTypeDesc WorkDistributionProbe = [] {
    ShaderTypeDesc desc =
        EngineShaderComputeProbeType("EngineShaderWorkDistributionProbe", "WorkDistributionProbe",
                                     "/Plugin/EngineShaderTests/Common/WorkDistributionProbes.rsf");
    desc.requiredFeatures |=
        rocks::shader::ShaderFeatureWaveOperations | rocks::shader::ShaderFeatureWaveSize32;
    return desc;
}();
inline constexpr ShaderTypeDesc MipPatternProbe =
    EngineShaderProbeType("EngineShaderMipPatternProbe",
                          "/Plugin/EngineShaderTests/Utility/UtilityProbes.rsf", "MipPatternPixel");
inline constexpr ShaderTypeDesc UtilityProbe = EngineShaderProbeType(
    "EngineShaderUtilityProbe", "/Plugin/EngineShaderTests/Utility/UtilityProbes.rsf",
    "UtilityProbePixel");

// 감시 재컴파일 self-test 타입이다(Docs/Design/ShaderSystem 16.3절 SSD78). 원문은 실행마다
// Programs/Sandbox/ShaderReload를 복사한 임시 시험 루트(/Plugin/SandboxReload —
// ReloadSourceDirectory)다.
inline constexpr ShaderTypeDesc ReloadColorPS =
    SandboxType("SandboxReloadColorPS", "/Plugin/SandboxReload/Reload.rsf", "ReloadColorPixel",
                rocks::shader::ShaderStagePixel);

// Sandbox가 등록하는 모든 셰이더 타입이다.
rocks::Span<const ShaderTypeDesc* const> AllTypes() noexcept;

// 프로세스의 엔진 셰이더 호스트다(Sandbox 타입·/Plugin/Sandbox 원문 디렉터리는 AttachHost가
// 넣는다).
rocks::render::EngineShaderHost& Host() noexcept;

// 호스트에 넣는 셰이더 범위다(ShaderSystem 16.1절 SSD48).
enum class SandboxShaderScope : rocks::uint8 {
    // 엔진 실행(--engine): Sandbox 시험 타입·원문 디렉터리를 넣지 않는다. 등록부는 엔진 모듈
    // 타입뿐이라 쿠커(asset-cook --engine)의 타입 집합과 같다 — 쿠킹 엔진 라이브러리를 열 수 있다.
    Engine,
    // self-test: Sandbox 시험 타입(/Plugin/Sandbox)과 엔진 셰이더 시험
    // 루트(/Plugin/EngineShaderTests)를 넣는다(SSD17 — 시험 타입은 시험 runner 등록부에만, 공급자로
    // 컴파일).
    SelfTest
};

// scope의 타입과 원문 디렉터리를 넣고 호스트를 modules의 서비스로 올린다(모듈 단계 시작 전).
// 실패하면 Error 로그와 그 오류다. 한 프로세스에서 한 번 붙인다.
rocks::Result<void> AttachHost(rocks::ModuleLoader& modules, SandboxShaderScope scope) noexcept;

// 호스트를 서비스에서 뗀다(모든 묶음 종료 뒤).
void DetachHost(rocks::ModuleLoader& modules) noexcept;

// self-test의 호스트 범위다: 호스트를 붙이고 엔진 묶음 사용자 하나를 잡아(RenderBase·공급자 모듈
// 시작 — 등록부는 엔진 묶음 한 번의 수명이다, RenderBase 9.12절 1항) Freeze한다. 파괴하면 엔진
// 묶음을 놓고 호스트를 뗀다.
// Sandbox 셰이더 원문(엔진 폴더의 형제 Programs/Sandbox/Shaders)이 있는가. 원문 트리 없이 실행
// 파일만 배포한 실행(iOS 앱 번들)은 false다.
bool SourcesAvailable() noexcept;

class SelfTestShaderHost {
public:
    explicit SelfTestShaderHost(rocks::ModuleLoader& modules) noexcept;
    ~SelfTestShaderHost() noexcept;
    SelfTestShaderHost(const SelfTestShaderHost&) = delete;
    SelfTestShaderHost& operator=(const SelfTestShaderHost&) = delete;

    bool IsReady() const noexcept {
        return frozen_;
    }

private:
    rocks::ModuleLoader& modules_;
    bool attached_ = false;
    bool engineGroup_ = false;
    bool frozen_ = false;
};

// 장치 하나의 엔진 렌더 자원(엔진 셰이더 집합 + 내장 자원 팩, RenderBase 9.12절 2항)이다. 만들 때
// 장치 소유 스레드에서 열고 활성 자원으로 둔다(이 실행 파일의 그리기 self-test는 활성 집합에서
// 셰이더를 고른다). 파괴하면 Retire한다.
class DeviceShaders {
public:
    DeviceShaders(rocks::Allocator& allocator, rocks::graphics::Device& device) noexcept;
    ~DeviceShaders() noexcept;
    DeviceShaders(const DeviceShaders&) = delete;
    DeviceShaders& operator=(const DeviceShaders&) = delete;

    // 열었다. 아니면 Problem 설명이 왜인지 말한다.
    bool IsReady() const noexcept;
    StringView Problem() const noexcept;

private:
    rocks::graphics::Device& device_;
    rocks::render::EngineRenderResources resources_;
    bool active_ = false;
};

// 감시 재컴파일 self-test 시험 루트의 디스크 디렉터리다(self-test 범위에서 호스트를 붙인 뒤 —
// 없으면 빈 값). SelfTestShaderHost가 파괴될 때 지운다.
StringView ReloadSourceDirectory() noexcept;

// 활성 엔진 렌더 자원의 셰이더 교체를 프레임 경계로 적용한다(EngineRenderResources::
// ApplyShaderUpdates — 파이프라인 캐시 없이). 교체했으면 true다. 활성 자원이 없으면 false다.
bool ApplyShaderUpdates() noexcept;

// 활성 집합의 형식 id와 공급자 revision(없으면 빈 값·0)이다.
StringView ActiveFormat() noexcept;
rocks::uint64 ActiveRevision() noexcept;

// 활성 집합에 타입이 있는가(거르기로 빠진 타입은 없다).
bool Has(const ShaderTypeDesc& type) noexcept;

// 활성 집합이다(파이프라인 캐시 요청용). 없으면 null이다.
rocks::render::ShaderSet* ActiveSet() noexcept;

// 활성 내장 자원 팩이다. 없으면 null이다.
const rocks::render::BuiltinResources* ActiveBuiltins() noexcept;

// 활성 집합에서 타입의 정규화 바인딩 layout(값 1)이다(상수 버퍼 slot 찾기 — RenderBase 9.11절).
// 없으면 null이다.
const rocks::shader::ShaderBindingLayout* Layout(const ShaderTypeDesc& type) noexcept;

// layout의 텍스처 slot(Graphics FindTextureSlot — Docs/Design/RenderBase 9.13절)이다. layout이
// 없거나 이름이 없으면 graphics::MaxResourceSlots(SetTexture가 무시하는 범위 밖 slot)다.
rocks::uint32 TextureSlot(const rocks::shader::ShaderBindingLayout* layout,
                          StringView name) noexcept;

// 활성 집합에서 타입의 텍스처 slot이다(위와 같다).
inline rocks::uint32 TextureSlot(const ShaderTypeDesc& type, StringView name) noexcept {
    return TextureSlot(Layout(type), name);
}

// 활성 집합의 장치 셰이더(첫 사용 생성)다. 활성 집합이 없으면 NotReady다.
rocks::Result<rocks::graphics::ShaderHandle> Get(const ShaderTypeDesc& type) noexcept;

// 활성 집합의 셰이더로 파이프라인을 만든다(desc의 셰이더 handle 칸은 이 함수가 채운다). 실패는
// 셰이더 찾기·생성 오류 또는 Device::CreatePipeline의 오류다.
rocks::Result<rocks::graphics::PipelineHandle>
CreateGraphicsPipeline(rocks::graphics::Device& device, const ShaderTypeDesc& vertex,
                       const ShaderTypeDesc& pixel, rocks::graphics::PipelineDesc desc) noexcept;
rocks::Result<rocks::graphics::PipelineHandle>
CreateComputePipeline(rocks::graphics::Device& device, const ShaderTypeDesc& compute,
                      rocks::graphics::ComputePipelineDesc desc) noexcept;

} // namespace sandbox::shaders
