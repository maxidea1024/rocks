#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 이미터 속성 포트의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절
// — UE 글자 그대로). class·서술·실행 객체가 같은 글을 쓴다.
namespace rocks::plume_emitter_properties_port {

inline constexpr StringView Type = "EmitterPropertiesPort";
inline constexpr StringView MemberPin = "Emitter";
inline constexpr StringView GetLocalSpace = "GetLocalSpace";
inline constexpr StringView GetBounds = "GetBounds";
inline constexpr StringView GetFixedBounds = "GetFixedBounds";
inline constexpr StringView SetFixedBounds = "SetFixedBounds";

// 펼친 VM 성분 수다(bool 1, vec3 3).
inline constexpr uint32 LocalSpaceOutputs = 1;
inline constexpr uint32 BoundsOutputs = 7;
inline constexpr uint32 SetFixedBoundsInputs = 8;

// GPU
// 함수(Docs/Design/Plume/08-Simulation/08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.1·8.31.2절)다.
// word: 0 IsLocalSpace, 1–7 경계(Valid, Min xyz, Max xyz), 8–14 고정 경계(같은 차례).
inline constexpr StringView GpuInclude =
    "/Engine/Private/Plume/Ports/PlumeEmitterPropertiesPort.rsh";
inline constexpr uint16 GpuWords = 15;
inline constexpr uint32 GpuLocalSpaceWord = 0;
inline constexpr uint32 GpuBoundsWord = 1;
inline constexpr uint32 GpuFixedBoundsWord = 8;

} // namespace rocks::plume_emitter_properties_port
