#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.h>

// 충돌 켬 교집합이다(Docs/Design/CollisionData.ko.md 2.2절).
namespace rocks {

namespace {

// UE CollisionEnabledIntersection의 행렬이다(E/Classes/Engine/EngineTypes.h:1883-1891). 첫 칸
// NoCollision을 뺀 다섯 값(QueryOnly … QueryAndProbe) 순서다.
constexpr uint32 IntersectionMatrixSize = CollisionEnabledCount - 1;

constexpr CollisionEnabled IntersectionMatrix[IntersectionMatrixSize][IntersectionMatrixSize] = {
    {CollisionEnabled::QueryOnly, CollisionEnabled::NoCollision, CollisionEnabled::QueryOnly,
     CollisionEnabled::NoCollision, CollisionEnabled::QueryOnly},
    {CollisionEnabled::NoCollision, CollisionEnabled::PhysicsOnly, CollisionEnabled::PhysicsOnly,
     CollisionEnabled::ProbeOnly, CollisionEnabled::ProbeOnly},
    {CollisionEnabled::QueryOnly, CollisionEnabled::PhysicsOnly, CollisionEnabled::QueryAndPhysics,
     CollisionEnabled::ProbeOnly, CollisionEnabled::QueryAndProbe},
    {CollisionEnabled::NoCollision, CollisionEnabled::ProbeOnly, CollisionEnabled::ProbeOnly,
     CollisionEnabled::ProbeOnly, CollisionEnabled::ProbeOnly},
    {CollisionEnabled::QueryOnly, CollisionEnabled::ProbeOnly, CollisionEnabled::QueryAndProbe,
     CollisionEnabled::ProbeOnly, CollisionEnabled::QueryAndProbe},
};

} // namespace

CollisionEnabled CollisionEnabledIntersection(CollisionEnabled a, CollisionEnabled b) noexcept {
    if (a == CollisionEnabled::NoCollision || b == CollisionEnabled::NoCollision) {
        return CollisionEnabled::NoCollision;
    }

    return IntersectionMatrix[static_cast<uint32>(a) - 1][static_cast<uint32>(b) - 1];
}

StringView PhysicalSurfaceNameOf(const CollisionSettings& settings, uint8 type) noexcept {
    if (type == DefaultPhysicalSurface) {
        return StringView(DefaultPhysicalSurfaceName);
    }

    for (const PhysicalSurfaceName& entry : settings.physicalSurfaces) {
        if (entry.type == type) {
            return entry.name.View();
        }
    }

    return StringView();
}

Result<void> ValidatePhysicalSurfaces(const CollisionSettings& settings, usize* badIndex) noexcept {
    const Array<PhysicalSurfaceName>& surfaces = settings.physicalSurfaces;
    for (usize index = 0; index < surfaces.Size(); ++index) {
        const PhysicalSurfaceName& entry = surfaces[index];
        bool bad = entry.type == DefaultPhysicalSurface || entry.type > MaxPhysicalSurface ||
                   entry.name.IsEmpty();
        for (usize other = 0; other < index && !bad; ++other) {
            bad = surfaces[other].type == entry.type;
        }

        if (bad) {
            if (badIndex != nullptr) {
                *badIndex = index;
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
