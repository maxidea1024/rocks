#include "SkyCarrierPanel.h"

#include "SkyCarrierLayout.h"
#include "SkyCarrierRig.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace sandbox {

namespace {

// 파라미터 이름이다(cockpit_displays.py STATE).
constexpr rocks::StringView VectorNames[] = {"Forward", "Up", "Velocity", "Ship"};
constexpr rocks::StringView ScalarNames[] = {"Speed", "Altitude", "Distance", "Throttle", "Load",
                                             "Gear",  "Flap",     "Ramp",     "Wing"};

constexpr double KilometersPerHour = 0.036;
constexpr double Meters = 0.01;
// 항모의 순항 속력(cm/s)이다. 장면에서는 구름이 흐르고 항모는 서 있으므로 계기의 속력에 더한다.
constexpr double CruiseSpeed = 9000.0;
// 이보다 느리면 가는 방향 대신 기수를 가리킨다(cm/s).
constexpr double SlowSpeed = 2000.0;

rocks::LinearColor ColorOf(const rocks::Vec3d& value) noexcept {
    return rocks::LinearColor(static_cast<float>(value.x), static_cast<float>(value.y),
                              static_cast<float>(value.z), 0.0f);
}

} // namespace

rocks::Result<void> SkyCarrierPanel::Create(rocks::World& world, rocks::ObjectHandle glass,
                                            rocks::ObjectHandle body) noexcept {
    static_assert(sizeof(VectorNames) / sizeof(VectorNames[0]) == VectorCount);
    static_assert(sizeof(ScalarNames) / sizeof(ScalarNames[0]) == ScalarCount);
    rocks::NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotReady);
    }

    const auto intern = [names](rocks::StringView text, rocks::Name& name) noexcept {
        auto made = names->TryIntern(text);
        if (!made) {
            return rocks::Result<void>::Failure(made.Error());
        }

        name = made.Value();
        return rocks::Result<void>::Success();
    };
    for (rocks::usize index = 0; index < VectorCount; ++index) {
        if (auto made = intern(VectorNames[index], vectors_[index]); !made) {
            return made;
        }
    }

    for (rocks::usize index = 0; index < ScalarCount; ++index) {
        if (auto made = intern(ScalarNames[index], scalars_[index]); !made) {
            return made;
        }
    }

    const Screen screens[] = {{glass, SkyCarrierLifterHudSlot}, {body, SkyCarrierLifterScreenSlot}};
    for (rocks::usize index = 0; index < 2; ++index) {
        const Screen& screen = screens[index];
        if (screen.mesh.IsNull()) {
            continue;
        }

        rocks::Result<void> created = world.With<rocks::MeshComponent>(
            screen.mesh, [&screen](rocks::MeshComponent& component) noexcept {
                return component.CreateDynamicMaterialInstance(screen.slot);
            });
        if (!created) {
            return created;
        }

        screens_[index] = screen;
    }

    return rocks::Result<void>::Success();
}

rocks::Result<void> SkyCarrierPanel::Update(rocks::World& world, const SkyCarrierPose& now,
                                            const SkyCarrierPose (&around)[3],
                                            const rocks::Vec3d& ship,
                                            const SkyCarrierControls& controls) noexcept {
    if (screens_[0].mesh.IsNull() && screens_[1].mesh.IsNull()) {
        return rocks::Result<void>::Success();
    }

    const rocks::Vec3d forward = now.rotation.RotateVector(rocks::Vec3d(1.0, 0.0, 0.0));
    const rocks::Vec3d up = now.rotation.RotateVector(rocks::Vec3d(0.0, 0.0, 1.0));
    const rocks::Vec3d velocity =
        (around[2].location - around[0].location) * (0.5 / SkyCarrierSteerStep);
    const rocks::Vec3d acceleration =
        (around[2].location - around[1].location * 2.0 + around[0].location) *
        (1.0 / (SkyCarrierSteerStep * SkyCarrierSteerStep));
    const rocks::Vec3d toShip = ship - now.location;
    const double speed = velocity.Length() + CruiseSpeed;
    const double load = 1.0 + rocks::Dot(acceleration, up) / SkyCarrierGravity;
    const rocks::LinearColor vectors[VectorCount] = {
        ColorOf(forward), ColorOf(up), ColorOf(SkyCarrierDirection(velocity + forward * SlowSpeed)),
        ColorOf(SkyCarrierDirection(toShip))};
    // 바퀴의 문이 움직이는 동안도 바퀴가 움직이는 중으로 보인다.
    const float gear =
        rocks::math::Clamp(1.0f - controls[SkyCarrierChannel::MainLeg] *
                                      (1.0f - controls[SkyCarrierChannel::MainDoors] * 0.5f),
                           0.0f, 1.0f);
    const float scalars[ScalarCount] = {
        static_cast<float>(speed * KilometersPerHour),
        static_cast<float>(now.location.z * Meters),
        static_cast<float>(toShip.Length() * Meters),
        controls.throttle,
        static_cast<float>(rocks::math::Clamp(load, 0.0, 9.9)),
        gear,
        rocks::math::Clamp(controls[SkyCarrierChannel::FlapL], 0.0f, 1.0f),
        controls[SkyCarrierChannel::Ramp],
        controls[SkyCarrierChannel::Fold]};
    for (const Screen& screen : screens_) {
        if (screen.mesh.IsNull()) {
            continue;
        }

        rocks::Result<void> sent = world.With<rocks::MeshComponent>(
            screen.mesh, [this, slot = screen.slot, &vectors,
                          &scalars](rocks::MeshComponent& component) noexcept {
                rocks::Result<void> result = rocks::Result<void>::Success();
                for (rocks::usize index = 0; index < VectorCount && result; ++index) {
                    result = component.SetMaterialVector(slot, vectors_[index], vectors[index]);
                }

                for (rocks::usize index = 0; index < ScalarCount && result; ++index) {
                    result = component.SetMaterialScalar(slot, scalars_[index], scalars[index]);
                }

                return result;
            });
        if (!sent) {
            return sent;
        }
    }

    return rocks::Result<void>::Success();
}

} // namespace sandbox
