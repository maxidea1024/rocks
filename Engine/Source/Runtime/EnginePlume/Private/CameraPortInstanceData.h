#pragma once

#include "CameraPortDistance.h"
#include "CameraPortRank.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <EnginePlume/PlumeSplitScreenType.h>

namespace rocks {

class PlumeSystemInstance;

// CameraPort 인스턴스 하나의 값이다(UE FCameraDataInterface_InstanceData — Docs/Design/Plume/
// 09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.3절). InitInstance가 묶음의 블록에 만들고
// DestroyInstance가 없앤다. tick이 카메라 값을 채우고 VM 함수는 읽기만 한다. 예외는
// CalculateParticleDistancesCPU(RequiresSerial — 한 스레드)가 넣는 pendingDistances와 경고 표지다.
// - cameraLocation: 시뮬레이션 위치(LWC tile 기준, cm). cameraRotation: 도. cameraFov: 수평 도.
// - viewportSize: pixel(가로, 세로). nearClipPlane: cm.
// - pendingDistances: 이번 프레임 VM이 넣은 거리. sortedDistances: 지난 프레임 거리(가까운 차례).
//   ranks: sortedDistances의 ID 차례 순위 표(같은 ID는 가장 가까운 순위 하나).
// - warnedNoCamera·warnedAppendFailure: 이 초기화에서 그 경고를 남겼는가(PUD283 빈도).
// - instance: 경고 글의 시스템 이름을 읽는 인스턴스(인스턴스 수명 동안 주소가 그대로다).
struct CameraPortInstanceData {
    explicit CameraPortInstanceData(Allocator& allocator) noexcept
        : pendingDistances(allocator), sortedDistances(allocator), ranks(allocator) {
    }

    Vec3 cameraLocation;
    Rotator<double> cameraRotation;
    float cameraFov = 0.0f;
    Vec2 viewportSize;
    float nearClipPlane = 0.0f;
    PlumeSplitScreenType splitScreen = PlumeSplitScreenType::None;
    Array<CameraPortDistance> pendingDistances;
    Array<CameraPortDistance> sortedDistances;
    Array<CameraPortRank> ranks;
    bool warnedNoCamera = false;
    bool warnedAppendFailure = false;
    const PlumeSystemInstance* instance = nullptr;
};

static_assert(alignof(CameraPortInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
