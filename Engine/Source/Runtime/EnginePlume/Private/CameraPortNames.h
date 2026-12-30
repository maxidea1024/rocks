#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// CameraPort의 이름·판·성분 수다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md
// 9.18.2절 — UE NiagaraDataInterfaceCamera.cpp의 이름 그대로). 서술 테이블과 실행 객체가 같이 쓴다.
namespace rocks::camera_port {

inline constexpr StringView Type = "CameraPort";
inline constexpr StringView MemberPin = "Camera interface";
inline constexpr StringView SplitScreenTypeName = "PlumeSplitScreenType";

inline constexpr StringView GetFieldOfView = "GetFieldOfView";
inline constexpr StringView GetCameraProperties = "GetCameraPropertiesCPU/GPU";
inline constexpr StringView QueryClosestParticles = "QueryClosestParticlesCPU";
inline constexpr StringView CalculateParticleDistances = "CalculateParticleDistancesCPU";
inline constexpr StringView GetSplitscreenInfo = "GetSplitscreenInfo";

// 함수 판이다(UE FNiagaraCameraDIFunctionVersion::LatestVersion = AddCPUViewportAndNearPlane).
inline constexpr uint32 FunctionVersion = 6;

// 성분 수(VM slot)다.
inline constexpr uint32 FieldOfViewOutputs = 1;
// 위치 3 + Forward 3 + Up 3 + Right 3 + Viewport Size 2 + Near Clip Plane 1.
inline constexpr uint32 CameraPropertiesOutputs = 15;
// Particle ID 2 + Max Valid Results 1.
inline constexpr uint32 QueryClosestInputs = 3;
inline constexpr uint32 QueryClosestOutputs = 1;
// Particle ID 2 + Particle Position World 3.
inline constexpr uint32 CalculateDistancesInputs = 5;
inline constexpr uint32 SplitscreenOutputs = 1;

} // namespace rocks::camera_port
