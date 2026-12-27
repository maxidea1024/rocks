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

} // namespace rocks::plume_renderer_info_port
