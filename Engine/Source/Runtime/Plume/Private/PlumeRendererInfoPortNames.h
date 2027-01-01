#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 렌더러 정보 포트의 이름 글과 함수 모양이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절 — UE 글자 그대로). class·서술·실행 객체가 같은 글을
// 쓴다.
namespace rocks::plume_renderer_info_port {

inline constexpr StringView SpriteType = "SpriteRendererInfoPort";
inline constexpr StringView SpriteMemberPin = "SpriteRendererInfo";
inline constexpr StringView MeshType = "MeshRendererInfoPort";
inline constexpr StringView MeshMemberPin = "MeshRendererInfo";

inline constexpr StringView IsValid = "IsValid";
inline constexpr StringView GetSourceMode = "GetSourceMode";
inline constexpr StringView GetAlignment = "GetAlignment";
inline constexpr StringView GetFacingMode = "GetFacingMode";
inline constexpr StringView GetSubUVDetails = "GetSubUVDetails";
inline constexpr StringView GetNumMeshes = "GetNumMeshes";
inline constexpr StringView GetMeshLocalBounds = "GetMeshLocalBounds";

// 함수 판이다(Sprite는 0뿐, Mesh는 UE ENDIMeshRendererInfoVersion::AddSizeToMeshLocalBounds).
inline constexpr uint32 SpriteFunctionVersion = 0;
inline constexpr uint32 MeshFunctionVersion = 1;

// 함수 입력·출력 성분 수다(bool·int·enum 1, vec2 2, vec3 3).
inline constexpr uint32 ScalarOutputs = 1;
inline constexpr uint32 SubUvOutputs = 3;
inline constexpr uint32 BoundsInputs = 1;
inline constexpr uint32 BoundsOutputs = 9;

// GPU 서술이다(Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md 8.29.2절). 두 class가
// include 하나와 word 0–2(subImageBlend, SubImageSize x·y)를 같이 쓴다.
inline constexpr StringView GpuInclude = "/Engine/Private/Plume/Ports/PlumeRendererInfoPort.rsh";
inline constexpr uint16 SpriteGpuWords = 7;
inline constexpr uint16 MeshGpuWords = 5;
// word 자리다: 공통 0–2, sprite 3–6, mesh 3–4.
inline constexpr uint32 GpuSubImageBlendWord = 0;
inline constexpr uint32 GpuSubImageSizeWord = 1;
inline constexpr uint32 GpuSpriteValidWord = 3;
inline constexpr uint32 GpuSpriteSourceModeWord = 4;
inline constexpr uint32 GpuSpriteAlignmentWord = 5;
inline constexpr uint32 GpuSpriteFacingWord = 6;
inline constexpr uint32 GpuMeshCountWord = 3;
inline constexpr uint32 GpuMeshDataWord = 4;
// mesh 포트 데이터의 메시마다 float 수(min xyz, max xyz — UE MeshDataBuffer).
inline constexpr uint32 GpuMeshDataFloats = 6;

} // namespace rocks::plume_renderer_info_port
