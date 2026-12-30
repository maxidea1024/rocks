#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// Export 포트의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md — UE 글자
// 그대로). class·서술·실행 객체가 같은 글을 쓴다.
namespace rocks::plume_export_port {

inline constexpr StringView Type = "ExportPort";
inline constexpr StringView MemberPin = "Export interface";
inline constexpr StringView StoreParticleData = "StoreParticleData";
inline constexpr StringView ExportParticleData = "ExportParticleData";

// 펼친 VM 성분 수다(입력 Store Data 1 + Position 3 + Size 1 + Velocity 3, 출력 bool 1).
inline constexpr uint32 Inputs = 8;
inline constexpr uint32 Outputs = 1;

} // namespace rocks::plume_export_port
