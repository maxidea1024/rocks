#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 셰이더 특성이다(Docs/Design/MaterialSystem 8.3절 — UE FMaterialShaderParameters 대응).
// 번역 결과에서 만들고(MaterialCompiler MakeMaterialShaderTraits), pass 셰이더 타입·정점 입력
// 타입의 거르기와 셰이더 집합 id(8.6절)가 읽는다. 쿠커(Developer)와 게임(Runtime)이 함께 쓰므로
// 장치 없는 MaterialSchema에 둔다.
//
// 사용 예:
//   MaterialShaderTraits traits(allocator);
//   ... MakeMaterialShaderTraits(translation, desc, quality, traits) ...
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteMaterialShaderTraits(traits, bytes); !written) { ... }
namespace rocks::material {

// 정규 바이트 형식 버전이다(배치가 바뀌면 올린다 — 셰이더 집합 id가 바뀐다).
inline constexpr uint32 MaterialShaderTraitsVersion = 28;

struct MaterialShaderTraits {
    explicit MaterialShaderTraits(Allocator& allocator) noexcept : customOutputs(allocator) {
    }

    MaterialDomain domain = MaterialDomain::Surface;
    BlendMode blendMode = BlendMode::Opaque;
    bool twoSided = false;
    // 쓰는 shading model 집합 비트다(Renderer 14.2절 번호).
    uint32 shadingModels = 0;
    // 반투명 블렌드 모드일 때만 의미가 있다(아니면 기본값).
    TranslucencyPass translucencyPass = TranslucencyPass::AfterDepthOfField;
    bool writesVelocity = false;
    bool castsShadow = true;
    bool usesWpo = false;
    bool usesPreviousWpo = false;
    bool usesPdo = false;
    bool usesOpacityMask = false;
    // 굴절(distortion pass)을 쓴다(UE IsDistorted — Translucent·Additive·AlphaComposite이고
    // 굴절 방식이 None이 아님, Renderer 28.4절 — 버전 3)다.
    bool usesDistortion = false;
    // 정점·픽셀 문맥이 쓰는 문맥 기능 집합과 최소 기능 등급이다(6.4절 capability, 19.3절).
    MaterialContextFeatureMask vertexFeatures = NoMaterialContextFeatures;
    MaterialContextFeatureMask pixelFeatures = NoMaterialContextFeatures;
    MaterialCapabilityTier minimumTier = MaterialCapabilityTier::Mobile;
    // 결과가 있는 custom 출력 이름이다(6.11절 표 순서).
    Array<String> customOutputs;
    // 엔진 기본 머티리얼이다(늘 컴파일 대상 — UE bUsedAsSpecialEngineMaterial).
    bool engineDefaultMaterial = false;
    MaterialQualityLevel quality = MaterialQualityLevel::None;
    // 표면 저장 배치다(6.11절 LS-G3 — 버전 2).
    MaterialSurfaceLayout surface{};
    // DeferredDecal 영역이 쓰는 속성(MaterialDecalWrite* 비트 — 연결 출력, Renderer 30.5절 개정
    // 133)이다. 다른 영역은 0이다(버전 4).
    uint8 decalWrites = 0;
    // Surface 영역의 DBuffer decal 응답(UE MaterialDecalResponse)이다. 다른 영역은 None이다(쓰지
    // 않는 칸으로 셰이더 집합 id가 갈리지 않게 — 버전 4).
    DecalResponse decalResponse = DecalResponse::None;
    // ClearCoat 아래 법선으로 번역·컴파일했다(Renderer 32.4절 RS9a2 — 번역 대상
    // clearCoatBottomNormal, 생성 정의 CLEAR_COAT_BOTTOM_NORMAL). ClearCoat를 내지 않는 머티리얼은
    // false다(설정을 읽지 않는다 — 버전 5). 렌더러는 값이 자기 설정과 다른 ClearCoat 머티리얼을
    // 그리지 않는다.
    bool clearCoatBottomNormal = false;
    // Eye 홍채 법선으로 번역·컴파일했다(Renderer 32.10.4절 RS9b5b — 번역 대상 irisNormal, 생성
    // 정의 IRIS_NORMAL). Eye를 내지 않는 머티리얼은 false다(버전 7). 렌더러는 값이 자기 설정과 다른
    // Eye 머티리얼을 그리지 않는다.
    bool irisNormal = false;
    // 결과에서 닿는 scene texture 읽기의 id 집합(SceneTextureId 비트 — UE UsedSceneTextures)이다.
    // 사용자 scene texture(id 32 이상)는 넣지 않는다. 렌더러가 Forward+ view의 GBuffer 읽기 경고에
    // 쓴다(Renderer 28.7.1절 — 버전 6).
    uint32 usedSceneTextures = 0;
    // 결과에서 닿는 DBuffer 조회가 있다(UE bUsesDBufferTextureLookup — Deferred view 경고, 버전 6).
    bool usesDBufferLookup = false;
    // 광원 함수 atlas에 그릴 수 있다(UE bIsLightFunctionAtlasCompatible — 월드 위치·장면 깊이·
    // 장면 텍스처·texcoord 조작이 없거나 설정 lightFunctionAtlasCompatible, Renderer 32.14.7절
    // RS9e4). LightFunction 영역만 값이 있다(다른 영역 false — 버전 8).
    bool lightFunctionAtlasCompatible = false;
    // Forward+ screen-space 반사 설정을 읽었는가와 그 값이다(Renderer 34.2절 RS10d — 번역 대상
    // forwardScreenSpaceReflections, 생성 정의 FORWARD_SCREEN_SPACE_REFLECTIONS, 버전 9). 읽지
    // 않는 머티리얼은 None이다(ForwardScreenSpaceReflectionUse 규칙).
    ForwardScreenSpaceReflectionUse forwardScreenSpaceReflections =
        ForwardScreenSpaceReflectionUse::None;
    // 반투명 contact shadow를 추적한다(Renderer 34.2절 RS10f — traits contactShadows ∧ 반투명
    // blend, 생성 정의 MATERIAL_CONTACT_SHADOWS, 버전 10). 렌더러는 반투명 pass에 장면
    // 깊이·GBuffer를 묶는다.
    bool contactShadows = false;
    // 반투명 조명 방식이다(Renderer 52.12절 TLV6a — UE TranslucencyLightingMode, 생성 정의
    // TRANSLUCENCY_LIGHTING_MODE, 버전 11). 반투명 blend ∧ Unlit 밖 모델을 내는 머티리얼만 그
    // 값이고 다른 머티리얼은 SurfacePerPixelLighting(볼륨을 읽지 않음)이다. 렌더러는 Deferred
    // view에서 볼륨 방식이면 반투명 pass의 볼륨 조명 퍼뮤테이션을 쓴다.
    TranslucencyLightingMode translucencyLightingMode =
        TranslucencyLightingMode::SurfacePerPixelLighting;
    // 반투명 blend 머티리얼이 custom depth에 그려진다(Renderer 51.9.5절 PP6b — UE
    // IsTranslucencyWritingCustomDepth, 버전 12). 다른 블렌드는 false다.
    bool translucentCustomDepthWrites = false;
    // 후처리 머티리얼의 emissive에 렌더러가 pre-exposure를 곱한다(Renderer 51.9.6절 PP6c, 버전 13).
    // 자리가 tone map 앞이고 배율을 끄지 않았고 Modulate가 아닌 PostProcess 영역만 true다.
    bool postPreExposedOutput = false;
    // 하늘을 대신하는 메시다(Renderer 53.2절 FU2 — UE IsSky, 버전 15). Surface 영역만 값이 있다.
    // 렌더러는 깊이를 쓰지 않는 sky pass로만 그린다.
    bool isSky = false;
    // 인스턴스가 WPO 평가를 끄거나 끄기 거리를 넘어도 WPO를 계산한다(Renderer 53.5절 FU5 — UE
    // bAlwaysEvaluateWorldPositionOffset, 생성 정의 MATERIAL_ALWAYS_EVALUATE_WPO, 버전 16). WPO가
    // 없으면 false다.
    bool alwaysEvaluatesWpo = false;
    // 반투명이 TAA 이력을 덜 쓰게 한다(Renderer 53.8절 FU8 — UE bEnableResponsiveAA, 버전 17).
    // 반투명 blend만 값이 있다. 셰이더는 읽지 않는다.
    bool responsiveAntialiasing = false;
    // 표면이 화면에서 움직이는 무늬를 가진다(Renderer 54.1절 TS1 — UE bHasPixelAnimation, 버전 18).
    // Surface 영역의 Opaque·Masked만 값이 있다. 렌더러가 velocity에 표시를 쓴다.
    bool hasPixelAnimation = false;
    // 반투명이 깊이만 쓰고 velocity는 그 깊이와 카메라 이동으로 구하게 한다(Renderer 54.6절 TS5a —
    // UE bIsTranslucencyVelocityFromDepth, 버전 19). writesVelocity인 반투명만 값이 있다.
    bool velocityFromDepth = false;
    // 화소마다의 temporal 반응성을 낸다(TemporalResponsivenessOutput 결과가 있다 — Renderer 54.6절,
    // 버전 19). 불투명·Masked면 서 있어도 머티리얼 velocity로 그린다.
    bool usesTemporalResponsiveness = false;
    // 화소마다의 motion vector offset을 낸다(MotionVectorWorldOffsetOutput 결과가 있다 — Renderer
    // 54.7절 TS5b, 버전 19).
    bool usesMotionVectorOffset = false;
    // Radia의 앞층 반사를 받는 반투명이다(Renderer 37.5r절 RD9c — UE bAllowFrontLayerTranslucency,
    // 버전 20). 다른 블렌드는 false다.
    bool frontLayerTranslucency = false;
    // 표면 뒤의 빛을 색으로 통과시키는 합성을 쓴다(LayeredSurface 10.3절 — 생성 정의
    // MATERIAL_COMPOSES_TRANSMITTANCE, 버전 21). 렌더러가 블렌드 상태를 고를 때 읽는다. 반투명 밖은
    // false다.
    bool composesTransmittance = false;
    // 지형 grass map이 읽을 것이 있다(GrassWeight나 PhysicalMaterial 결과, World Position Offset —
    // Renderer 55.7절, 버전 22). 에디터가 component마다 grass map을 그리는 셰이더를 컴파일한다.
    bool usesTerrainGrass = false;
    // Polyte가 표면을 밀어낸다(Docs/Design/Polyte 9장 — 생성 정의 MATERIAL_USES_DISPLACEMENT, 버전
    // 23). tessellation이 켜졌고 Displacement에 값이 이어진 Surface 영역의 Opaque·Masked만 참이다.
    bool usesDisplacement = false;
    // 광선으로 구하는 그림자(광선 추적 그림자와 경로 추적)를 드리운다(Docs/Design/RayScene 1.4절 —
    // UE bCastRayTracedShadows, 버전 24). 반투명도 기본이 참이다. castsShadow는 그림자 맵의 것이라
    // 반투명이면 거의 거짓이다. Surface 밖의 영역은 늘 참이다.
    bool castsRayTracedShadow = true;
    // RuntimeVirtualTextureOutput 노드에 연결한 출력의 bit다(MaterialVirtualTextureOutput —
    // Docs/Design/VirtualTexture 6.3절, 버전 25). 0이면 가상 텍스처에 그리지 않는다.
    uint8 virtualTextureOutputs = 0;
    // 런타임 가상 텍스처를 읽는다(Docs/Design/VirtualTexture 7.6절 — 생성 정의
    // MATERIAL_USES_VIRTUAL_TEXTURE, 버전 26). 읽을 수 없는 형식의 번역에서는 false다.
    bool usesVirtualTexture = false;
    // 광선이 맞은 표면의 물리 재질을 내는 Surface 머티리얼이다(RenderTracePhysicalMaterial 결과가
    // 있다 — Docs/Design/MaterialSystem 21.6절, 버전 27). 렌더러가 광선 요청으로 그리는 셰이더를
    // 컴파일한다.
    bool usesSurfaceMaterialTrace = false;
    // 화소의 모양(opacity mask와 pixel depth offset)이 시간이나 카메라에 따라 달라진다(버전 28 —
    // Docs/Design/VirtualShadows 9.7절). 물체가 가만히 있어도 그림자를 다시 그려야 한다. 셰이더는
    // 읽지 않는다.
    bool animatesPixelShape = false;
};

// traits의 정규 바이트를 out 끝에 덧붙인다(8.3절 배치 — little-endian). 오류: 이름이 u32 길이를
// 넘음 CapacityExceeded, 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void> WriteMaterialShaderTraits(const MaterialShaderTraits& traits,
                                                                Array<uint8>& out) noexcept;

// 정규 바이트를 해석해 out을 채운다(out.customOutputs는 비우고 채운다). consumed는 읽은 byte
// 수다. 오류: 버전·열거 값·길이가 맞지 않음 CorruptData, 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void> ReadMaterialShaderTraits(Span<const uint8> bytes,
                                                               MaterialShaderTraits& out,
                                                               usize& consumed) noexcept;

// 정규 바이트의 고정 부분만 해석한다(16절 MSR20 — 할당하지 않는다: custom 출력 이름은 길이만
// 검사하고 건너뛰고 수만 준다. pass 셰이더 타입 거르기가 조합마다 부른다). consumed는 읽은 byte
// 수(이름 포함)다. 오류: 버전·열거 값·길이가 맞지 않음 CorruptData.
ROCKS_MATERIALSCHEMA_API Result<void> ReadMaterialShaderTraitsFixed(Span<const uint8> bytes,
                                                                    MaterialShaderTraitsFixed& out,
                                                                    usize& consumed) noexcept;

} // namespace rocks::material
