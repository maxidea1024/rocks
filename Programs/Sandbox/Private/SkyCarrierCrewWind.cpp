#include "SkyCarrierCrewWind.h"

#include "SkyCarrierCatapult.h"
#include "SkyCarrierMeshMaterial.h"

#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace sandbox {

namespace {

// 천은 메시의 첫 재질 슬롯이다(SkyCarrierCrew.cpp의 Role).
constexpr rocks::int32 ClothSlot = 0;

// 순항하는 갑판의 바람, 애프터버너를 켠 뒤, 사출하는 순간의 세기다.
constexpr double Breeze = 0.12;
constexpr double BurnerWind = 0.4;
constexpr double LaunchBlast = 1.0;
constexpr double BurnerStart = 36.2;
constexpr double BurnerRise = 1.2;
constexpr double BlastRise = 0.5;
constexpr double BlastHold = 0.8;
constexpr double BlastFall = 4.0;

} // namespace

double SkyCarrierFlutterAt(double deckSeconds) noexcept {
    const auto rise = [deckSeconds](double start, double length) noexcept {
        return rocks::math::SmoothStep(start, start + length, deckSeconds);
    };
    const double blown = Breeze + (BurnerWind - Breeze) * rise(BurnerStart, BurnerRise) +
                         (LaunchBlast - BurnerWind) * rise(SkyCarrierCatapultSeconds, BlastRise);
    return rocks::math::Lerp(blown, Breeze,
                             rise(SkyCarrierCatapultSeconds + BlastRise + BlastHold, BlastFall));
}

rocks::Result<void> SkyCarrierCrewWind::Add(rocks::World& world,
                                            rocks::ObjectHandle mesh) noexcept {
    if (auto named = SkyCarrierMaterialName(world, "Flutter", flutter_); !named) {
        return named;
    }

    return crew_.TryEmplaceBack(mesh) ? rocks::Result<void>::Success()
                                      : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

rocks::Result<void> SkyCarrierCrewWind::Update(rocks::World& world, double deckSeconds) noexcept {
    const double flutter = SkyCarrierFlutterAt(deckSeconds);
    for (const rocks::ObjectHandle& mesh : crew_) {
        const auto material = SkyCarrierMeshMaterial(world, mesh, ClothSlot);
        if (!material) {
            return rocks::Result<void>::Failure(material.Error());
        }

        if (auto set = SetSkyCarrierScalar(world, material.Value(), flutter_, flutter); !set) {
            return set;
        }
    }

    return rocks::Result<void>::Success();
}

} // namespace sandbox
