#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// trace·투영 방식이다(UE EEnvQueryTrace — Docs/Design/AiRuntime 12.2절).
ROCKS_ENUM()
enum class EnvQueryTrace : uint8 {
    // trace하지 않는다.
    None,
    // navmesh raycast·투영이다.
    Navigation,
    // 충돌 채널 trace다.
    GeometryByChannel,
    // 충돌 profile trace다.
    GeometryByProfile,
    // navmesh raycast가 막힌 점만 물리 trace로 다시 본다(벽만 막는다).
    NavigationOverLedges
};

// 물리 trace 모양이다(UE EEnvTraceShape).
ROCKS_ENUM()
enum class EnvTraceShape : uint8 {
    Line,
    Box,
    Sphere,
    Capsule
};

// overlap 모양이다(UE EEnvOverlapShape).
ROCKS_ENUM()
enum class EnvOverlapShape : uint8 {
    Box,
    Sphere,
    Capsule
};

// 경로 시험 방식이다(UE EEnvTestPathfinding).
ROCKS_ENUM()
enum class EnvTestPathfinding : uint8 {
    // 경로가 있는지(bool 시험)다.
    PathExist,
    // 경로 비용이다.
    PathCost,
    // 경로 길이(cm)다.
    PathLength
};

} // namespace rocks
