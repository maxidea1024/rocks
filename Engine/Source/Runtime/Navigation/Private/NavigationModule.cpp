// Navigation 모듈 수명 객체, 형식 등록, 설정 검사, 모듈 할당기와 작은 값
// 형식(Docs/Design/Navigation 2.1·2.2·4.2절).
#include "NavValidation.h"

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavPath.h>
#include <Navigation/Navigation.module.generated.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationModule.h>

namespace rocks {

namespace {

// Navigation 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). Recast hook은 처음 지을 때 건다
// (RecastRuntime — 모듈 시작 전에 짓는 시험·도구도 같은 hook을 쓴다).
class NavigationModuleImplementation final : public DefaultModuleImplementation {};

bool InRange(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value >= minimum && value <= maximum;
}

bool NonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

} // namespace

Allocator& NavigationAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다(프로세스 종료 때 남은 navmesh가 있어도 할당기가 먼저 사라지지
    // 않게).
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

Result<void> NavAgentSettings::Validate(const NavAgentSettings& settings) noexcept {
    const bool extentValid = navigation::IsValidExtent(settings.defaultQueryExtent);
    if (!InRange(settings.radius, 0.0f, MaxNavAgentSize) ||
        !InRange(settings.height, 0.0f, MaxNavAgentSize) || !NonNegative(settings.maxStepHeight) ||
        !InRange(settings.maxSlope, 0.0f, MaxNavAgentSlope) || !extentValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void>
NavMeshGenerationSettings::Validate(const NavMeshGenerationSettings& settings) noexcept {
    const bool knownPartitioning = static_cast<uint8>(settings.partitioning) <=
                                   static_cast<uint8>(NavRegionPartitioning::Layers);
    if (!math::IsFinite(settings.tileSize) || settings.tileSize < MinNavTileSize ||
        !InRange(settings.cellSize, MinNavCellSize, MaxNavCellSize) ||
        !InRange(settings.cellHeight, MinNavCellSize, MaxNavCellSize) ||
        !NonNegative(settings.minRegionArea) || !NonNegative(settings.mergeRegionSize) ||
        !NonNegative(settings.maxSimplificationError) || !knownPartitioning ||
        settings.maxSearchNodes < MinNavSearchNodes ||
        settings.maxSearchNodes > MaxNavSearchNodes || !math::IsFinite(settings.heuristicScale) ||
        settings.heuristicScale < MinNavHeuristicScale ||
        !NonNegative(settings.verticalDeviationFromGroundCompensation)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

NavGeometry::NavGeometry() noexcept
    : vertices(NavigationAllocator()), indices(NavigationAllocator()) {
}

Result<void> NavGeometry::AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    const usize base = vertices.Size();
    if (base > static_cast<usize>(NumericLimits<uint32>::Max()) - 3) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (!vertices.TryReserve(base + 3) || !indices.TryReserve(indices.Size() + 3)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 용량을 잡았으므로 아래 추가는 실패하지 않는다.
    (void)vertices.TryPushBack(a);
    (void)vertices.TryPushBack(b);
    (void)vertices.TryPushBack(c);
    const uint32 first = static_cast<uint32>(base);
    (void)indices.TryPushBack(first);
    (void)indices.TryPushBack(first + 1);
    (void)indices.TryPushBack(first + 2);
    return Result<void>::Success();
}

NavPath::NavPath() noexcept : points(NavigationAllocator()) {
}

double NavPath::Length() const noexcept {
    double length = 0.0;
    for (usize i = 1; i < points.Size(); ++i) {
        length += (points[i].location - points[i - 1].location).Length();
    }

    return length;
}

Result<void> RegisterNavigationTypes(ModuleRegistration& registration) noexcept {
    return generated::Navigation::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::NavigationModuleImplementation, Navigation)
