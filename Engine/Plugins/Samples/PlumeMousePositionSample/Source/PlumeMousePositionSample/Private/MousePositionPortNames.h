#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// MousePositionPort의 이름·판·성분 수다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 — UE NiagaraDataInterfaceMousePosition.cpp의 이름
// 그대로). 서술 테이블과 실행 객체가 같이 쓴다.
namespace rocks::mouse_position_port {

inline constexpr StringView Type = "MousePositionPort";
inline constexpr StringView MemberPin = "MousePosition interface";
inline constexpr StringView GetMousePosition = "GetMousePosition";
inline constexpr StringView NormalizedInput = "Normalized";
inline constexpr StringView PosXOutput = "PosX";
inline constexpr StringView PosYOutput = "PosY";

// 함수 판이다(UE 서명에 판이 없다).
inline constexpr uint32 FunctionVersion = 0;

// 성분 수(VM slot)다: Normalized 1, PosX·PosY 2.
inline constexpr uint32 GetMousePositionInputs = 1;
inline constexpr uint32 GetMousePositionOutputs = 2;

} // namespace rocks::mouse_position_port
