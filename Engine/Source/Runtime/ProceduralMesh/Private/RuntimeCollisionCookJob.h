#pragma once

#include "RuntimeCollisionCookTestHooks.h"

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Physics/PhysicsSettings.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <Task/WorkerScheduler.h>

namespace rocks::detail {

// 컴포넌트 하나의 충돌 형상을 미리 만드는 작업이다(Docs/Design/DynamicMesh 4.6절). 하위 시스템이
// 작업이 끝날 때까지 쥔다. 작업 스레드는 shape의 원소와 error만 쓰고, 게임 스레드는 끝난 뒤에만
// 읽는다.
struct RuntimeCollisionCookJob {
    ObjectHandle component;
    // 컴포넌트가 이 요청을 아직 기다리는지 가린다.
    uint32 ticket = 0;
    SharedPtr<RuntimeCollisionShape> shape;
    Vec3d scale;
    PhysicsSettings settings;
    // 보낼 때의 시험 접점이다.
    RuntimeCollisionCookTestHooks hooks;
    // 몸체가 돌지 않고 끝나면 Cancelled로 남는다.
    ErrorCode error = ErrorCode::Cancelled;
    WorkerTaskHandle task;
};

} // namespace rocks::detail
