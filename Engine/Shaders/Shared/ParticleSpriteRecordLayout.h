// sprite 입자 묶음 레코드의 배치다(Docs/Design/Renderer 53.13절 FU13a). 묶음마다 장면 자원
// particleData(RGBA32Uint typed)에 레코드 하나를 두고, 정점 입력 PlumeSprite가 그리기 상수
// vertexInputRecord 위치에서 읽는다. C++ 채우기(Renderer PackParticleSpriteRecord)와 HLSL이 같은
// 번호를 쓴다. 실수 칸은 float bit 그대로다(정수 형식 버퍼라 작은 정수 bit가 0으로 눌리지 않는다).
// 배치를 바꾸면 53.13절·셰이더·채우기를 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

// MeshDraw.drawFlags bit(C++ MeshDrawFlagParticleIdentity): 색인 없이 instance 번호를 입자 번호로
// 쓴다. 1·2·16은 DecalDefinitions.h, 4·8은 AlphaHoldoutDefinitions.h다.
#define MESH_DRAW_FLAG_PARTICLE_IDENTITY 32

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_PARTICLE_RECORD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_PARTICLE_RECORD_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 레코드 안 uint4 번호 ----
// (float 값 시작 dword, float 간격, half 값 시작 번호(half 단위), half 간격)이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordValuesUint4 = 0;
// (플래그, dynamic parameter 유효 mask, cutout 정점 시작 dword, GPU Scene 행)이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordHeaderUint4 = 1;
// 월드 공간 입자의 기준점 상위(xyz)와 시뮬레이션 tick 초(w)다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordOriginHighUint4 = 2;
// 기준점 하위(xyz)와 macro UV 반지름 cm(w)다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordOriginLowUint4 = 3;
// SubUV (가로 수, 세로 수, 1 / 가로, 1 / 세로)다(UE SubImageSize).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordSubImageUint4 = 4;
// (거리 혼합 1 / 범위, 최소 거리² × 그 값, 회전 배율, 회전 bias)다(UE
// CameraFacingBlend.yz·RotationScale· RotationBias).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordFacingUint4 = 5;
// 픽셀 coverage 색 섞기 비율 RGBA다(UE PixelCoverageColorBlend).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordCoverageUint4 = 6;
// 구·원통 법선 중심의 월드 위치 상위·하위와 원통 축이다(UE
// NormalsSphereCenter·NormalsCylinderUnitDirection).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordNormalCenterHighUint4 = 7;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordNormalCenterLowUint4 = 8;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordNormalAxisUint4 = 9;
// 속성 offset 표(uint4 하나에 넷)와 속성 기본값 표(속성마다 float4 하나)다. 번호는 아래 속성
// 번호다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordOffsetsUint4 = 10;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordDefaultsUint4 = 17;
// 레코드 하나의 uint4 수다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteRecordUint4Count = 42;

// ---- 속성 번호(C++ render::RenderSpriteAttribute와 같은 순서) ----
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePosition = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeVelocity = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeRotation = 2;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeSize = 3;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeColor = 4;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeFacing = 5;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeAlignment = 6;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeSubImage = 7;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeCameraOffset = 8;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeUvScale = 9;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePivot = 10;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeNormalizedAge = 11;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeMaterialRandom = 12;
// dynamic parameter 0–3은 13–16이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeDynamicParameter = 13;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousPosition = 17;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousVelocity = 18;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousRotation = 19;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousSize = 20;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousFacing = 21;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousAlignment = 22;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousCameraOffset = 23;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributePreviousPivot = 24;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAttributeCount = 25;

// ---- 속성 offset 값 ----
// 속성이 없다(기본값을 읽는다). half bit보다 먼저 본다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleNoAttributeOffset = ~0u;
// half 값 버퍼의 성분 번호라는 표시다(UE NiagaraParticleAccess.ush의 최상위 bit).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleHalfAttributeBit = 1u << 31;

// ---- 플래그 ----
// 입자 값이 물체의 local 공간이다(UE bLocalSpace).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFlagLocalSpace = 1u;
// 이전 프레임 속성으로 velocity를 낸다(UE AccurateMotionVectors).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFlagAccurateMotion = 2u;
// SubUV 프레임 사이를 섞는다(UE SubImageBlendMode).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFlagSubImageBlend = 4u;
// 1픽셀보다 작은 sprite를 키우고 색을 줄인다(UE PixelCoverageEnabled).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFlagPixelCoverage = 8u;
// 카메라 축에서 HMD roll을 뺀다(UE bRemoveHMDRollInVR).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFlagRemoveHmdRoll = 16u;
// 정렬·facing·법선 방식과 cutout 정점 수(0·4·8)의 자리다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAlignmentShift = 8;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAlignmentMask = 3u;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingShift = 10;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingMask = 7u;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteNormalsShift = 13;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteNormalsMask = 3u;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteCutoutShift = 16;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteCutoutMask = 15u;

// ---- 방식 값(C++ enum과 같다) ----
// UE ENiagaraSpriteAlignment.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAlignmentUnaligned = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAlignmentVelocity = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteAlignmentCustom = 2;
// UE ENiagaraSpriteFacingMode.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingCamera = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingCameraPlane = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingCustomVector = 2;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingCameraPosition = 3;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteFacingCameraDistanceBlend = 4;
// UE NormalsType.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteNormalsCameraFacing = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteNormalsSpherical = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleSpriteNormalsCylindrical = 2;

ROCKS_SHADER_STATIC_ASSERT(ParticleSpriteRecordOffsetsUint4 +
                                   (ParticleSpriteAttributeCount + 3) / 4 ==
                               ParticleSpriteRecordDefaultsUint4,
                           "the offset table must end where the default table starts");
ROCKS_SHADER_STATIC_ASSERT(ParticleSpriteRecordDefaultsUint4 + ParticleSpriteAttributeCount ==
                               ParticleSpriteRecordUint4Count,
                           "the particle sprite record must end with the default table");

#undef ROCKS_PARTICLE_RECORD_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
