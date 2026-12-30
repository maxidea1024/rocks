#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectTraceParams.h>
#include <SmartObjects/SmartObjectUserCapsule.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// 입구와 자리를 확인하는 값이다(UE FSmartObjectSlotValidationParams — Docs/Design/SmartObject
// 5.2절). SmartObjectSlotValidationFilter가 들어갈 때와 나올 때의 것을 하나씩 가진다.
ROCKS_STRUCT()
struct SmartObjectSlotValidationParams {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectSlotValidationParams(Allocator& allocator) noexcept
        : navigationFilter(allocator), groundTrace(allocator), transitionTrace(allocator) {
    }

    // 거짓이면 navmesh의 기본 filter다.
    ROCKS_PROPERTY(Edit, Category = "Validation") bool useNavigationFilter = false;
    ROCKS_PROPERTY(Edit, Category = "Validation", EnableIf = "useNavigationFilter")
    NavQueryFilter navigationFilter;
    // 확인이 입구를 옮길 수 있는 범위다. 입구를 가운데 둔 상자의 절반 크기(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Validation", Units = "Centimeters")
    Vec3d searchExtents{5.0, 5.0, 40.0};
    // 입구를 바닥에 맞출 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Validation") SmartObjectTraceParams groundTrace;
    // 입구와 자리, 그 사이가 막혔는지 볼 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Validation") SmartObjectTraceParams transitionTrace;
    // 참이면 사용자의 nav agent 크기를, 거짓이면 userCapsule을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Validation") bool useNavigationCapsuleSize = false;
    ROCKS_PROPERTY(Edit, Category = "Validation", EnableIf = "!useNavigationCapsuleSize")
    SmartObjectUserCapsule userCapsule;
};

} // namespace rocks
