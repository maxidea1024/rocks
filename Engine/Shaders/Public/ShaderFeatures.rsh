// 형식 기능 매크로다(Docs/Design/EngineShaders 3.2절·4.1절 A01, ShaderSystem 11.1절 SC10).
//
// 정의 조립(ShaderPreprocessDefines)이 형식 정의 features 어휘를 늘 0·1로 정의한다:
// - ROCKS_FEATURE_COMPUTE: compute 단계(모든 형식 1).
// - ROCKS_FEATURE_WAVE_OPERATIONS: SM 6 웨이브 연산(D3D12_SM6·VULKAN_SM5 1). 그룹 단위 연산은
//   Common/WaveOperations.rsh(SL1), 웨이브 안에서 일 나누기는 Common/WorkDistribution.rsh로 쓴다(결정 SLD5).
// - ROCKS_FEATURE_WAVE_SIZE_32: 웨이브 크기를 32로 고정하는 CS(D3D12_SM6·VULKAN_SM5 1). 런타임 확인 기능이라
//   쓰는 셰이더 타입이 요구 기능에 적고, 엔트리에 ROCKS_WAVE_SIZE_32를 단다(Platform.rsh).
// - ROCKS_FEATURE_VERTEX_VIEWPORT_LAYER_OUTPUT: VS layer·viewport 출력. 런타임 확인 기능이라 원문은
//   퍼뮤테이션 정의로만 가른다(SS 7.2절 7항).
// - ROCKS_FEATURE_TYPED_UAV_LOAD: 형식 확장 typed UAV load(지금 D3D12_SM6만 1).
// - ROCKS_FEATURE_DEBUG_PIXEL_UAV: 개발 전용 PS 진단 버퍼(D3D12_SM6·VULKAN_SM5·METAL_SM5, 결정
//   SLD18).
// - ROCKS_FEATURE_SAMPLE_RATE_SHADING: PS 입력 SV_SampleIndex(모든 형식 1). 런타임 확인 기능이라
//   쓰는 셰이더 타입이 요구 기능에 적는다(SS 7.2절 7항 개정 77).
// - ROCKS_FEATURE_PIXEL_STORAGE: PS storage image 쓰기(D3D12·D3D11·Vulkan·GLES 형식 1). 런타임 확인
//   기능이라 쓰는 셰이더 타입이 요구 기능에 적는다(SS 7.2절 13항 개정 88).
// - ROCKS_FEATURE_ADAPTIVE_SURFACE: 다층 표면 화소 데이터(D3D12·D3D11·Vulkan 데스크톱 형식 1). 장치
//   능력이 아니라 플랫폼 결정이다(LayeredSurface 8.4절).
// - ROCKS_FEATURE_RAY_QUERY: 셰이더 안 광선 추적(D3D12·Vulkan 데스크톱 형식 1). 런타임 확인 기능이라 쓰는
//   셰이더 타입이 요구 기능에 적는다(RayScene 3장).
//
// 이 파일은 정의를 만들지 않고 빠진 것을 컴파일 오류로 막는다(Rocks는 정의되지 않은 기능 매크로를
// 0으로 보지 않는다 — UE Definitions.usf와 다른 점, 4.1절). 형식 차이는 이 매크로와 Platform.rsh
// 매크로로만 가른다(3.5절).
//
// 사용 예:
//   #if ROCKS_FEATURE_WAVE_OPERATIONS
//   ... 웨이브 경로 ...
//   #else
//   ... groupshared 경로 ...
//   #endif
#pragma once

#if !defined(ROCKS_FEATURE_COMPUTE) || !defined(ROCKS_FEATURE_WAVE_OPERATIONS) ||                  \
    !defined(ROCKS_FEATURE_VERTEX_VIEWPORT_LAYER_OUTPUT) || !defined(ROCKS_FEATURE_TYPED_UAV_LOAD) || \
    !defined(ROCKS_FEATURE_DEBUG_PIXEL_UAV) || !defined(ROCKS_FEATURE_SAMPLE_RATE_SHADING) ||      \
    !defined(ROCKS_FEATURE_PIXEL_STORAGE) || !defined(ROCKS_FEATURE_ADAPTIVE_SURFACE) ||            \
    !defined(ROCKS_FEATURE_RAY_QUERY) || !defined(ROCKS_FEATURE_WAVE_SIZE_32)
#error "every ROCKS_FEATURE_* must be defined by the shader compiler (ShaderSystem SC10)"
#endif

#if (ROCKS_FEATURE_COMPUTE != 0 && ROCKS_FEATURE_COMPUTE != 1) ||                                  \
    (ROCKS_FEATURE_WAVE_OPERATIONS != 0 && ROCKS_FEATURE_WAVE_OPERATIONS != 1) ||                  \
    (ROCKS_FEATURE_TYPED_UAV_LOAD != 0 && ROCKS_FEATURE_TYPED_UAV_LOAD != 1) ||                    \
    (ROCKS_FEATURE_DEBUG_PIXEL_UAV != 0 && ROCKS_FEATURE_DEBUG_PIXEL_UAV != 1) ||                  \
    (ROCKS_FEATURE_SAMPLE_RATE_SHADING != 0 && ROCKS_FEATURE_SAMPLE_RATE_SHADING != 1) ||          \
    (ROCKS_FEATURE_PIXEL_STORAGE != 0 && ROCKS_FEATURE_PIXEL_STORAGE != 1) ||                      \
    (ROCKS_FEATURE_ADAPTIVE_SURFACE != 0 && ROCKS_FEATURE_ADAPTIVE_SURFACE != 1) ||                \
    (ROCKS_FEATURE_RAY_QUERY != 0 && ROCKS_FEATURE_RAY_QUERY != 1) ||                              \
    (ROCKS_FEATURE_WAVE_SIZE_32 != 0 && ROCKS_FEATURE_WAVE_SIZE_32 != 1)
#error "ROCKS_FEATURE_* must be 0 or 1"
#endif
