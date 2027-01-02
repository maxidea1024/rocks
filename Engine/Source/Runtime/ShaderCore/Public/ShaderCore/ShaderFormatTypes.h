#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 셰이더 형식의 공용 어휘다(Docs/Design/ShaderSystem 12.2.1절 SSD1). 형식 정의 읽기
// (ShaderCompilerCommon)와 런타임(셰이더 집합·Graphics 장치)이 같은 정의를 쓰도록 Runtime 모듈
// ShaderCore에 둔다: backend, 단계 비트, 기능 비트, 장치 요구 비트, 셰이더 모델 버전, 단계별 상한.
// 형식 정의 파일(JSON)의 어휘 철자와 읽기·검증은 ShaderCompilerCommon(ShaderFormatDefinition.h)에
// 있다.
//
// 사용 예:
//   if ((facts.features & ShaderFeatureWaveOperations) != 0 &&
//       (type.stage & ShaderStageCompute) != 0) { ... }
namespace rocks::shader {

// 형식 id의 최대 byte 수(NUL 포함)다.
inline constexpr usize MaxShaderFormatIdBytes = 32;

// 상한이 없다는 표지다(uavTotal이 없는 형식, uniform 에뮬레이션이 없는 형식의 uniformVectors).
inline constexpr uint32 NoShaderLimit = NumericLimits<uint32>::Max();

enum class ShaderBackend : uint8 {
    D3D12,
    D3D11,
    Vulkan,
    Metal,
    // OpenGL ES backend다(UE EWindowsRHI::OpenGL과 같은 이름, 12.3절).
    OpenGL
};

// 단계 비트("stages"·"uavStages").
enum ShaderStageBits : uint32 {
    ShaderStageVertex = 1u << 0,
    ShaderStagePixel = 1u << 1,
    ShaderStageCompute = 1u << 2
};

// 지원 기능 비트("features"). "이 형식이 그 기능을 쓰는 셰이더를 컴파일한다"는 뜻이다. 셰이더
// 타입이 요구한 기능이 없으면 그 형식에서 쿠킹하지 않는다(2절, 12.2절 거르기).
//
// 기능은 두 범주다(15절 결정 12).
// - 장치 보장 기능: 형식의 deviceRequirements가 보장하므로 그 형식을 고른 장치는 늘 쓸 수 있다.
// - 런타임 확인 기능(RuntimeCheckedShaderFeatures): 같은 형식 안에서도 장치마다 다르다. 런타임
//   형식 선택은 이 기능으로 장치를 거르지 않고, 셰이더 집합이 장치 능력(Graphics DeviceCaps)과
//   대조해 없는 장치에서 그 셰이더 생성을 Unsupported로 막는다. 호출자(렌더러)가 대체 경로를
//   고른다.
enum ShaderFeatureBits : uint32 {
    ShaderFeatureCompute = 1u << 0,
    // SM 6 웨이브 연산(2절, UE EShaderOptionalDataKey::ShaderModel6에 해당).
    ShaderFeatureWaveOperations = 1u << 1,
    // VS 출력 SV_RenderTargetArrayIndex·SV_ViewportArrayIndex(7.2절 7항). 런타임 확인 기능이다.
    // 장치 쪽 값은 DeviceCaps의 vertexViewportLayerOutput이다.
    ShaderFeatureVertexViewportLayerOutput = 1u << 2,
    // 형식 확장 typed UAV load(R32 밖 형식의 typed UAV 읽기, 11.1절 E8). 장치 보장 기능이며 D3D12는
    // 장치 요구 D3D12_TYPED_UAV_LOAD_ADDITIONAL_FORMATS로 보장한다.
    ShaderFeatureTypedUavLoad = 1u << 3,
    // 개발 전용 PS 진단 버퍼(7.2절 12항, 16.1절 SSD34). 런타임 확인 기능이다(Vulkan PS 쓰기가 선택
    // 기능 fragmentStoresAndAtomics다).
    ShaderFeatureDebugPixelUav = 1u << 4,
    // PS 입력 SV_SampleIndex(표본 빈도 shading, 7.2절 7항 개정 77). 런타임 확인 기능이다(Vulkan
    // 선택 기능 sampleRateShading). 장치 쪽 값은 DeviceCaps의 sampleRateShading이다.
    ShaderFeatureSampleRateShading = 1u << 5,
    // PS storage image 쓰기(7.2절 13항 개정 88 — VS·PS UAV 금지의 둘째 예외, Renderer 52.11절
    // TLV5b1). 런타임 확인 기능이다(Vulkan 선택 기능 fragmentStoresAndAtomics, ES 3.2 PS storage
    // 최소 보장 0). 장치 쪽 값은 DeviceCaps의 pixelStores다.
    ShaderFeaturePixelStorage = 1u << 6,
    // 다층 표면 화소 데이터(Docs/Design/LayeredSurface 8.4절 LSD13, UE bSupportsAdaptiveGBuffer).
    // 장치 능력이 아니라 플랫폼 결정이다: 켠 형식만 렌더 경로 DeferredLayered를 쿠킹한다. 화소
    // 저장 이미지는 pixelStorage가 따로 요구한다.
    ShaderFeatureAdaptiveSurface = 1u << 7,
    // RayQuery와 RaytracingAccelerationStructure(SM 6.5 inline ray tracing — Docs/Design/RayScene
    // 3장). 런타임 확인 기능이다: 형식이 컴파일할 수 있어도 장치가 광선 추적을 못 할 수 있다. 장치
    // 쪽 값은 DeviceCaps의 rayQuery다.
    ShaderFeatureRayQuery = 1u << 8,
    // wave 크기를 32로 고정하는 compute 셰이더(Docs/Design/Polyte 13.6절 PYD104, UE
    // CFLAG_Wave32). waveOperations가 있는 형식에만 둔다. 런타임 확인 기능이다: 쓸 수 있는 크기가
    // 장치마다 다르다. 장치 쪽 값은 DeviceCaps의 waveSize32다. 이 기능을 적은 셰이더만
    // ROCKS_WAVE_SIZE_32를 쓸 수 있다.
    ShaderFeatureWaveSize32 = 1u << 9
};

// 모든 기능 비트다(SC10이 기능마다 ROCKS_FEATURE_<이름>을 정의한다 — 어휘를 더하면 이 값도 바꾼다).
inline constexpr uint32 AllShaderFeatures =
    ShaderFeatureCompute | ShaderFeatureWaveOperations | ShaderFeatureVertexViewportLayerOutput |
    ShaderFeatureTypedUavLoad | ShaderFeatureDebugPixelUav | ShaderFeatureSampleRateShading |
    ShaderFeaturePixelStorage | ShaderFeatureAdaptiveSurface | ShaderFeatureRayQuery |
    ShaderFeatureWaveSize32;

// 런타임 확인 기능 비트 묶음이다. 나머지 기능은 장치 보장 기능이다. 셰이더 라이브러리 항목은
// 요구 기능 가운데 이 비트만 담는다(12.2절).
inline constexpr uint32 RuntimeCheckedShaderFeatures =
    ShaderFeatureVertexViewportLayerOutput | ShaderFeatureDebugPixelUav |
    ShaderFeatureSampleRateShading | ShaderFeaturePixelStorage | ShaderFeatureRayQuery |
    ShaderFeatureWaveSize32;

// feature 비트 하나가 런타임 확인 기능인가.
constexpr bool IsRuntimeCheckedShaderFeature(uint32 feature) noexcept {
    return (feature & RuntimeCheckedShaderFeatures) != 0;
}

// 장치 요구 비트("deviceRequirements"). 런타임 backend가 장치를 고를 때 대조한다.
enum ShaderDeviceRequirementBits : uint32 {
    DeviceRequiresD3DFeatureLevel11_0 = 1u << 0,
    DeviceRequiresD3D12ShaderModel6_6 = 1u << 1,
    DeviceRequiresVulkan1_1 = 1u << 2,
    DeviceRequiresOpenGL4_3 = 1u << 3,
    DeviceRequiresOpenGLES3_2 = 1u << 4,
    DeviceRequiresGlArbEs32Compatibility = 1u << 5,
    // glClipControl(GL_ARB_clip_control — 데스크톱 core) 또는 glClipControlEXT(GL_EXT_clip_control
    // — ES context)로 클립 공간을 D3D와 같게 둘 수 있다(정의 이름 "GL_clip_control").
    DeviceRequiresGlClipControl = 1u << 6,
    // D3D12 TypedUAVLoadAdditionalFormats(typedUavLoad 기능의 장치 보장, 11.1절 E8).
    DeviceRequiresD3D12TypedUavLoadAdditionalFormats = 1u << 7,
    // Vulkan dualSrcBlend 기능(형식 사실 dualSourceBlending의 장치 보장 — Renderer 32.12절 RS9d1,
    // 정의 이름 "VULKAN_DUAL_SRC_BLEND").
    DeviceRequiresVulkanDualSrcBlend = 1u << 8,
    // dual-source 블렌드: 데스크톱 core context(GL 3.3 core) 또는 ES context의
    // GL_EXT_blend_func_extended(정의 이름 "GL_blend_func_extended").
    DeviceRequiresGlBlendFuncExtended = 1u << 9,
    // Vulkan fragmentStoresAndAtomics 기능(pixelStorage 기능의 장치 보장 — Docs/Design/
    // VirtualShadows 5.6절 VSD13, 정의 이름 "VULKAN_FRAGMENT_STORES"). PC 형식만 요구한다.
    DeviceRequiresVulkanFragmentStores = 1u << 10,
    // Vulkan subgroup 연산(waveOperations 기능의 장치 보장, 정의 이름
    // "VULKAN_SUBGROUP_OPERATIONS"): compute와 픽셀 단계에서 기본·투표·산술·ballot·shuffle 연산을
    // 모두 쓸 수 있다.
    DeviceRequiresVulkanSubgroupOperations = 1u << 11
};

// 형식의 플랫폼 분류 비트("platformClass" — Docs/Design/ShaderSystem 16.5절 SSD89, UE DDSPI
// bIsMobile·bIsPC·bIsConsole). UE처럼 서로 독립이다(GLES31_PC는 Mobile과 Pc 둘 다). 머티리얼 번역
// 대상의 isMobile·isPc·isConsole이 이 값이다.
enum ShaderPlatformClassBits : uint32 {
    ShaderPlatformClassMobile = 1u << 0,
    ShaderPlatformClassPc = 1u << 1,
    ShaderPlatformClassConsole = 1u << 2
};

// 형식의 기능 등급이다("capabilityTier" — Docs/Design/ShaderSystem 12.1절 개정 73, 머티리얼 요구
// MSR9, UE ERHIFeatureLevel의 머티리얼 용도). DXC 셰이더 모델과 따로다: VULKAN_SM5·METAL_SM5는 DXC
// 6_0으로 컴파일하지만 등급은 Sm5다(UE SP_VULKAN_SM5·SP_METAL_SM5 = ERHIFeatureLevel::SM5). 순서가
// 등급 순서이고 머티리얼 MaterialCapabilityTier와 같은 값이다.
enum class ShaderCapabilityTier : uint8 {
    Mobile = 0,
    Sm5 = 1,
    Sm6 = 2
};

// 렌더 경로 비트다(Docs/Design/ShaderSystem 12.2절 SSD25 개정 75, Renderer 25.2절 — UE
// r.ForwardShading처럼 쓰지 않는 경로의 base pass 타입을 거른다). 프로젝트 쿠킹 설정이 정한다.
enum ShaderRenderPathBits : uint32 {
    ShaderRenderPathForwardPlus = 1u << 0,
    ShaderRenderPathDeferred = 1u << 1,
    // base pass가 GBuffer 대신 다층 표면 화소 데이터를 쓰는 Deferred다(Docs/Design/LayeredSurface
    // 8.4절). 기능 adaptiveSurface가 있는 형식에만 있다(ShaderRenderPathsForFormat).
    ShaderRenderPathDeferredLayered = 1u << 2
};

// 모든 렌더 경로 비트다(라이브러리 머리의 u8 칸에 들어간다).
inline constexpr uint32 AllShaderRenderPaths =
    ShaderRenderPathForwardPlus | ShaderRenderPathDeferred | ShaderRenderPathDeferredLayered;

// Deferred view가 쓰는 경로 비트다. GBuffer를 읽지 않는 Deferred 전용 타입은 이 값을 적는다.
inline constexpr uint32 DeferredShaderRenderPaths =
    ShaderRenderPathDeferred | ShaderRenderPathDeferredLayered;

// decal을 DBuffer로 받는 경로다(base pass가 표면에 적용한다).
inline constexpr uint32 DBufferShaderRenderPaths =
    ShaderRenderPathForwardPlus | ShaderRenderPathDeferredLayered;

// 쿠킹 설정의 렌더 경로를 features를 가진 형식에 맞춘다. adaptiveSurface가 없는 형식은
// DeferredLayered 대신 Deferred를 쿠킹한다(UE도 그런 플랫폼에서 Blendable GBuffer로 간다).
constexpr uint32 ShaderRenderPathsForFormat(uint32 renderPaths, uint32 features) noexcept {
    if ((renderPaths & ShaderRenderPathDeferredLayered) == 0 ||
        (features & ShaderFeatureAdaptiveSurface) != 0) {
        return renderPaths;
    }

    return (renderPaths & ~static_cast<uint32>(ShaderRenderPathDeferredLayered)) |
           ShaderRenderPathDeferred;
}

// 모든 플랫폼 분류 비트다(라이브러리 머리의 u8 칸에 들어간다).
inline constexpr uint32 AllShaderPlatformClasses =
    ShaderPlatformClassMobile | ShaderPlatformClassPc | ShaderPlatformClassConsole;

// 셰이더 모델·언어 버전(major.minor)이다. 셰이더 모델 6.6은 {6, 6}, MSL 2.4는 {2, 4}다.
struct ShaderVersion {
    uint8 major = 0;
    uint8 minor = 0;

    friend constexpr bool operator==(ShaderVersion, ShaderVersion) noexcept = default;
};

// 단계별 상한(7.2절 4항)이다. 모든 상한은 job 형식의 이 값으로 검사한다(프로필 공통 상한은 없다).
// 핵심 최소 보장을 넘는 값은 장치 요구이며, 런타임 형식 선택이 장치 능력과 대조한다.
struct ShaderFormatLimits {
    uint32 constantBuffers = 0;
    uint32 sampledTextures = 0;
    uint32 storageBuffers = 0;
    uint32 storageImages = 0;
    uint32 samplers = 0;
    // 파이프라인 전체 UAV 수(D3D Tier 1 FL 11.0의 8). 없으면 NoShaderLimit.
    uint32 uavTotal = NoShaderLimit;
    // UAV(구조화 버퍼 쓰기·storage image)를 쓸 수 있는 단계 비트. 데스크톱 공통은 CS만이다.
    uint32 uavStages = 0;
    uint32 renderTargets = 0;
    uint32 interStageVectors = 0;
    uint32 rootConstantBytes = 0;
    // GLES 상수 버퍼 에뮬레이션의 단계별 vec4 합계 상한(VS·PS·CS 순). 에뮬레이션이 없으면
    // NoShaderLimit.
    uint32 uniformVectors[3] = {NoShaderLimit, NoShaderLimit, NoShaderLimit};
};

// backend 이름이다("D3D12"·"D3D11"·"Vulkan"·"Metal"·"OpenGL" — 형식 정의 어휘 철자, 정적 수명).
// 범위 밖이면 "unknown".
ROCKS_SHADERCORE_API const char* ShaderBackendName(ShaderBackend backend) noexcept;

} // namespace rocks::shader
