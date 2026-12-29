#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialBindlessMode.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialSurfaceEnums.h>

// 번역 대상이다(Docs/Design/MaterialSystem 6.9절 MS2b3, 19.3.4절). 번역 때 고르는 스위치(품질·형식
// 사실·샘플러 예산·bindless·프로필 기능·컴파일러 종류)가 읽는 값이다. 기본값은 UE 기본(품질 없음,
// PC 형식, 샘플러 16, bindless 꺼짐, 기능 꺼짐, 보통 컴파일러)이다. 번역은 읽은 항목을
// MaterialTranslation.consultedTarget에 기록한다.
//
// 사용 예:
//   MaterialTranslationTarget target;
//   target.quality = MaterialQualityLevel::High;
//   target.isPc = true;
namespace rocks::material {

// UE 형식 샘플러 상한 기본값이다(DataDrivenShaderPlatformInfo.cpp:163).
inline constexpr uint32 DefaultMaterialMaxSamplers = 16;
// 표면 Adaptive 예산 기본값이다(UE r.Substrate.BytesPerPixel 80·r.Substrate.ProjectClosuresPerPixel
// 4 — RenderUtils.cpp:2093–2106, 6.11절 LS-G3).
inline constexpr uint32 DefaultSurfaceBytesPerPixel = 80;
inline constexpr uint32 DefaultSurfaceClosuresPerPixel = 4;

struct MaterialTranslationTarget {
    MaterialQualityLevel quality = MaterialQualityLevel::None;
    // 형식 사실이다(UE DDSPI IsMobile·IsPC·IsConsole).
    bool isMobile = false;
    bool isPc = true;
    bool isConsole = false;
    // 형식의 샘플러 상한이다(Sampler Budget Switch).
    uint32 maxSamplers = DefaultMaterialMaxSamplers;
    MaterialBindlessMode bindless = MaterialBindlessMode::Disabled;
    // 프로필 기능이다.
    bool distanceFields = false;
    // 텍스처 에셋의 스트리밍 가상 텍스처다. 런타임 가상 텍스처(아래 runtimeVirtualTextures)와 다른
    // 기능이다.
    bool virtualTexturing = false;
    bool rayTracing = false;
    bool virtualizedGeometry = false;
    // 컴파일러 종류다(UE 머티리얼 프록시 굽기·Lightmass 컴파일러).
    bool proxyBake = false;
    bool lightBake = false;
    // Low 품질을 모바일 입력으로 흉내 낸다(UE r.Material.SimulateMobileForLowQuality).
    bool simulateMobileForLowQuality = false;
    // 표면 저장 예산이다(6.11절 LS-G3 — 플랫폼·품질별 값은 부르는 쪽이 UE GetClosurePerPixel대로
    // 고른다). Blendable이면 byte·closure 칸은 쓰지 않는다(closure 1·byte 20).
    MaterialSurfaceStorage surfaceStorage = MaterialSurfaceStorage::Blendable;
    uint32 surfaceBytesPerPixel = DefaultSurfaceBytesPerPixel;
    uint32 surfaceClosuresPerPixel = DefaultSurfaceClosuresPerPixel;
    // 프로젝트 셰이더 설정 ClearCoat 아래 법선이다(Renderer 32.4절 RS9a2 — TargetProfile
    // shaderSettings, UE r.ClearCoatNormal). ClearCoat를 내는 번역만 읽는다.
    bool clearCoatBottomNormal = false;
    // 프로젝트 셰이더 설정 Eye 홍채 법선이다(Renderer 32.10.4절 RS9b5b — UE r.IrisNormal). Eye를
    // 내는 번역만 읽는다.
    bool irisNormal = false;
    // 형식 사실 dual-source 블렌드다(Renderer 32.12절 RS9d2 — UE RHISupportsDualSourceBlending,
    // 셰이더 형식 정의 dualSourceBlending). ThinTranslucent를 내는 번역만 읽는다.
    bool dualSourceBlending = false;
    // 프로젝트 셰이더 설정 Forward+ screen-space 반사다(Renderer 34.2절 RS10d — UE
    // r.Mobile.ScreenSpaceReflections). MaterialTargetField::ForwardScreenSpaceReflections 규칙의
    // 번역만 읽는다.
    bool forwardScreenSpaceReflections = false;
    // 형식이 런타임 가상 텍스처를 읽을 수 있는가다(셰이더 형식의 pixelStorage — 페이지를 요청하려면
    // 픽셀 셰이더가 저장 이미지에 써야 한다). 거짓이면 읽는 노드가 비어 있을 때의 상수를 낸다
    // (Docs/Design/VirtualTexture 7.6절).
    bool runtimeVirtualTextures = false;
};

} // namespace rocks::material
