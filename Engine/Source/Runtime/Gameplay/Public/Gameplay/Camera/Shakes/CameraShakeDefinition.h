#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Gameplay/Camera/Shakes/CameraShakePatternSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// camera shake 하나의 정의다(UE shake 클래스 — UCameraShakeBase 파생 하나, Docs/Design/
// EngineRuntime 37.8.1절). 패턴이 하나면 그 패턴, 둘 이상이면 순서대로 겹쳐 거는 Composite다(UE
// UCompositeCameraShakePattern). 비면 시작할 수 없다.
//
// 정의의 주소가 shake 종류다(UE ShakeClass — singleInstance·StopAllInstancesOfCameraShake가
// 비교한다, ERD102). 그 정의로 시작한 shake가 끝날 때까지 정의를 살려 둔다(정적·소유 객체). 시작
// 때 패턴 값을 복사하므로 뒤에 값을 바꿔도 이미 시작한 shake는 그대로다.
//
// 사용 예:
//   CameraShakeDefinition hit(allocator);
//   hit.singleInstance = true;
//   (void)hit.patterns.TryPushBack(CameraShakePatternSettings{});   // Perlin 위치 흔들림
//   (void)director.StartCameraShake(hit);
ROCKS_STRUCT()
struct ROCKS_GAMEPLAY_API CameraShakeDefinition {
    ROCKS_GENERATED_BODY()

    explicit CameraShakeDefinition(Allocator& allocator) noexcept : patterns(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Camera Shake",
                   Help = "Restart the playing instance instead of starting another one.")
    bool singleInstance = false;
    ROCKS_PROPERTY(Edit, Category = "Camera Shake",
                   Help = "Patterns applied in order. More than one makes a composite shake.")
    Array<CameraShakePatternSettings> patterns;
};

// definition으로 shake를 시작할 수 있는지다: 패턴이 하나 이상이고 모든 값이 유한하다. 에셋을 검사할
// 때 쓴다. 거짓인 것을 시작하면 InvalidArgument다.
ROCKS_GAMEPLAY_API bool CanStartCameraShake(const CameraShakeDefinition& definition) noexcept;

} // namespace rocks
