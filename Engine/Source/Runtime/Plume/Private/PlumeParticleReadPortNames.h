#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// ParticleRead 포트의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.2절 — UE 글자 그대로). class·서술·실행 객체가 같은 글을 쓴다. 함수 차례는 UE
// GetFunctionsInternal 차례이고, 실행 객체의 함수 번호가 이 차례다.
namespace rocks::plume_particle_read_port {

inline constexpr StringView Type = "ParticleReadPort";
inline constexpr StringView MemberPin = "Particle Reader";
// specifier key다(속성 함수 20개 — 값은 `Particles.` 없는 속성 이름, PUD319).
inline constexpr StringView AttributeSpecifier = "Attribute";
// 원천 layout의 영속 ID 속성 이름이다(UE ParticleReadIDName "ID" + Plume 이름공간).
inline constexpr StringView IdAttribute = "Particles.ID";
inline constexpr StringView ParticlesNamespace = "Particles.";

inline constexpr StringView GetLocalSpace = "GetLocalSpace";
inline constexpr StringView GetNumSpawnedParticles = "Get Num Spawned Particles";
inline constexpr StringView GetIdAtSpawnIndex = "Get ID At Spawn Index";
inline constexpr StringView GetNumParticles = "Get Num Particles";
inline constexpr StringView GetParticleIndex = "Get Particle Index";
inline constexpr StringView GetParticleIndexFromIdTable = "Get Particle Index From ID Table";

inline constexpr StringView GetIntById = "Get Int By ID";
inline constexpr StringView GetBoolById = "Get Bool By ID";
inline constexpr StringView GetFloatById = "Get Float By ID";
inline constexpr StringView GetVector2DById = "Get Vector 2D By ID";
inline constexpr StringView GetVectorById = "Get Vector By ID";
inline constexpr StringView GetPositionById = "Get Position By ID";
inline constexpr StringView GetVector4ById = "Get Vector 4 By ID";
inline constexpr StringView GetColorById = "Get Color By ID";
inline constexpr StringView GetQuaternionById = "Get Quaternion By ID";
inline constexpr StringView GetIdById = "Get ID By ID";

inline constexpr StringView GetIntByIndex = "Get Int By Index";
inline constexpr StringView GetBoolByIndex = "Get Bool By Index";
inline constexpr StringView GetFloatByIndex = "Get Float By Index";
inline constexpr StringView GetVector2DByIndex = "Get Vector 2D By Index";
inline constexpr StringView GetVectorByIndex = "Get Vector By Index";
inline constexpr StringView GetVector4ByIndex = "Get Vector 4 By Index";
inline constexpr StringView GetPositionByIndex = "Get Position By Index";
inline constexpr StringView GetColorByIndex = "Get Color By Index";
inline constexpr StringView GetQuaternionByIndex = "Get Quaternion By Index";
inline constexpr StringView GetIdByIndex = "Get ID By Index";

// 판 0의 옛 이름이다(UE UpgradeFunctionCall — 판 1에서 GetIdAtSpawnIndex로 바뀜).
inline constexpr StringView LegacyGetSpawnedIdAtIndex = "Get Spawned ID At Index";

// 모든 함수의 판이다(UE LatestVersion = RenamedSpawnIndex).
inline constexpr uint32 FunctionVersion = 1;
inline constexpr uint32 FunctionCount = 26;

} // namespace rocks::plume_particle_read_port
