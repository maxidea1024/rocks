// mesh 입자 묶음 레코드의 배치다(Docs/Design/Renderer 53.13c절 FU13c). 앞 네 칸(값
// 구간·머리·기준점)은 sprite 레코드와 같다(ParticleSpriteRecordLayout.h). 정점 입력 PlumeMesh가
// 그리기 상수 vertexInputRecord 위치에서 읽는다. 배치를
// 바꾸면 53.13c절·셰이더·채우기(ParticleMeshRecords.cpp)를 함께 바꾼다.
#pragma once

#include "ParticleSpriteRecordLayout.h"
#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_PARTICLE_RECORD_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_PARTICLE_RECORD_CONSTANT inline constexpr rocks::uint32
#endif

// ---- 레코드 안 uint4 번호(0–3은 sprite와 같다) ----
// SubUV (가로 수, 세로 수, 1 / 가로, 1 / 세로)다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordSubImageUint4 = 4;
// 메시 배율(xyz)이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordScaleUint4 = 5;
// 메시 회전(정규화한 quaternion)이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordRotationUint4 = 6;
// 메시 offset(xyz, cm)이다. ParticleMeshFlagOffsetInWorld면 월드 벡터, 아니면 메시 공간이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordOffsetUint4 = 7;
// 고정 축(xyz, 단위 벡터)이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordLockedAxisUint4 = 8;
// 속성 offset 표와 기본값 표다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordOffsetsUint4 = 9;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordDefaultsUint4 = 14;
// 레코드 하나의 uint4 수다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshRecordUint4Count = 32;

// ---- 속성 번호(C++ render::RenderMeshParticleAttribute와 같은 순서) ----
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePosition = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeVelocity = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeRotation = 2;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeScale = 3;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeColor = 4;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeSubImage = 5;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeCameraOffset = 6;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeNormalizedAge = 7;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeMaterialRandom = 8;
// dynamic parameter 0–3은 9–12다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeDynamicParameter = 9;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePreviousPosition = 13;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePreviousVelocity = 14;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePreviousRotation = 15;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePreviousScale = 16;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributePreviousCameraOffset = 17;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshAttributeCount = 18;

// ---- 플래그(1·2·4는 sprite의 local 공간·정밀 이동·SubUV 섞기와 같다) ----
// 고정 축을 쓴다(UE bLockedAxisEnable).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFlagLockedAxis = 8u;
// 고정 축이 월드 공간이다. 아니면 물체의 local 공간이다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFlagLockedAxisInWorld = 16u;
// 메시 offset이 월드 벡터다. 아니면 메시 공간이다(UE bMeshOffsetIsWorldSpace).
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFlagOffsetInWorld = 32u;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingShift = 8;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingMask = 3u;

// ---- facing 값(C++ render::RenderMeshParticleFacing과 같다 — UE ENiagaraMeshFacingMode) ----
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingDefault = 0;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingVelocity = 1;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingCameraPosition = 2;
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshFacingCameraPlane = 3;

// 픽셀 단계로 보내는 입자 번호의 최상위 bit은 tangent 기저 부호가 음수라는 표시다. 묶음의 입자 수는
// 이 값 이하다.
ROCKS_PARTICLE_RECORD_CONSTANT ParticleMeshNegativeBasisBit = 1u << 31;

ROCKS_SHADER_STATIC_ASSERT(ParticleMeshRecordOffsetsUint4 + (ParticleMeshAttributeCount + 3) / 4 ==
                               ParticleMeshRecordDefaultsUint4,
                           "the offset table must end where the default table starts");
ROCKS_SHADER_STATIC_ASSERT(ParticleMeshRecordDefaultsUint4 + ParticleMeshAttributeCount ==
                               ParticleMeshRecordUint4Count,
                           "the particle mesh record must end with the default table");

#undef ROCKS_PARTICLE_RECORD_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
