#include "SkyCarrierBoost.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierMeshMaterial.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace sandbox {

namespace {

// 파동 고리 하나다: 점화하고 나타나는 시각과 퍼지는 시간(초), 처음과 끝의 반지름(m), 가장 세게
// 굴절시키는 거리(m), 앞면에 맺히는 물안개의 불투명도다. 첫 고리는 화면 밖까지 퍼진다.
struct Wave {
    double start;
    double length;
    double from;
    double to;
    double shift;
    double mist;
};

constexpr Wave WaveTable[SkyCarrierBoost::Waves] = {{0.0, 0.70, 4.0, 46.0, 4.5, 0.40},
                                                    {0.14, 0.60, 2.0, 22.0, 2.6, 0.30},
                                                    {0.38, 0.70, 1.5, 18.0, 2.2, 0.26},
                                                    {0.72, 0.80, 1.0, 15.0, 1.8, 0.22}};
// 표의 길이는 카메라에서 이 거리(cm)에 있을 때의 것이다. 고리는 기체를 따라가며 거리만큼 커져서
// 멀어져도 화면에서 같은 크기로 퍼진다. 태어난 자리에 두면 카메라가 0.1초 만에 뚫고 지난다.
constexpr double WaveDistance = 2500.0;
// 굴절 거리는 반지름의 이 몫을 넘지 않는다. 고리의 폭보다 멀리 밀면 그림이 접혀 겹친다.
constexpr double WaveReach = 0.17;

// 원뿔이 맺혀 있는 시간(초, 점화 뒤)과 크기(m: 길이, 반지름), 기체에서의 자리(cm)다.
constexpr double VaporStart = 0.10;
constexpr double VaporPeak = 0.24;
constexpr double VaporEnd = 0.85;
constexpr double VaporLength = 5.0;
constexpr double VaporRadius = 7.5;
constexpr double VaporGrowth = 0.9;
constexpr double VaporAhead = 550.0;
constexpr double VaporDensity = 0.55;

// 화염의 밝기(MI_JetFlame_Fighter의 Strength)와 애프터버너가 더하는 배율이다.
constexpr double FlameStrength = 11.0;
constexpr double BurnerGlow = 1.8;

rocks::Result<void> Intern(rocks::World& world, rocks::StringView parameter,
                           rocks::Name& name) noexcept {
    rocks::NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotReady);
    }

    auto made = names->TryIntern(parameter);
    if (!made) {
        return rocks::Result<void>::Failure(made.Error());
    }

    name = made.Value();
    return rocks::Result<void>::Success();
}

rocks::Result<void> Hide(rocks::World& world, rocks::ObjectHandle mesh) noexcept {
    return world.With<rocks::MeshComponent>(
        mesh, [](rocks::MeshComponent& component) noexcept { component.SetVisibility(false); });
}

// 메시의 머티리얼 값을 바꾼다. 머티리얼이 아직 없으면(material이 null) 아무것도 하지 않는다.
rocks::Result<void> SetScalar(rocks::World& world, rocks::RuntimeMaterialId material,
                              rocks::Name name, double value) noexcept {
    return material.IsNull() ? rocks::Result<void>::Success()
                             : world.GetRenderMaterialScene()->SetScalar(material, name,
                                                                         static_cast<float>(value));
}

// mesh를 pose에 scale(m)로 두고 보인다.
rocks::Result<void> Draw(rocks::World& world, rocks::ObjectHandle mesh, const SkyCarrierPose& pose,
                         const rocks::Vec3d& scale) noexcept {
    return world.With<rocks::MeshComponent>(
        mesh, [&pose, &scale](rocks::MeshComponent& component) noexcept {
            auto drawn = component.SetWorldLocationAndRotation(pose.location, pose.rotation);
            if (drawn) {
                drawn = component.SetRelativeScale(scale);
            }

            component.SetVisibility(true);
            return drawn;
        });
}

} // namespace

rocks::Result<void> SkyCarrierBoost::SetJet(rocks::World& world,
                                            const SkyCarrierRig& jet) noexcept {
    // 앞의 절반이 화염이고 뒤의 절반이 아지랑이다(SpawnExhaust).
    flameCount_ = 0;
    for (rocks::usize index = 0; index < jet.exhaustCount / 2; ++index) {
        flames_[flameCount_++] = jet.exhausts[index];
    }

    return Intern(world, "Strength", strength_);
}

rocks::Result<void> SkyCarrierBoost::AddWave(rocks::World& world,
                                             rocks::ObjectHandle mesh) noexcept {
    if (waveCount_ == Waves) {
        return rocks::Result<void>::Failure(rocks::ErrorCode::InvalidArgument);
    }

    auto made = Intern(world, "Shift", shift_);
    if (made) {
        made = Intern(world, "Mist", mist_);
    }

    if (made) {
        waves_[waveCount_++] = mesh;
    }

    return made;
}

rocks::Result<void> SkyCarrierBoost::SetVapor(rocks::World& world,
                                              rocks::ObjectHandle mesh) noexcept {
    auto made = Intern(world, "Amount", amount_);
    if (made) {
        vapor_ = mesh;
    }

    return made;
}

rocks::Result<void> SkyCarrierBoost::Update(rocks::World& world, const rocks::Vec3d& origin,
                                            double seconds) noexcept {
    const double since = seconds < 0.0 ? -1.0 : seconds - SkyCarrierBoostSeconds;
    const ShowcaseTourPose camera = SkyCarrierCourseCameraAt(origin, seconds);
    const SkyCarrierPose jet = SkyCarrierCoursePoseAt(origin, 0, seconds);
    const double far = (jet.location - camera.location).Length() / WaveDistance;
    for (rocks::usize index = 0; index < waveCount_; ++index) {
        const Wave& wave = WaveTable[index];
        const auto material = SkyCarrierMeshMaterial(world, waves_[index], 0);
        if (!material) {
            return rocks::Result<void>::Failure(material.Error());
        }

        const double age = (since - wave.start) / wave.length;
        if (since < 0.0 || age < 0.0 || age >= 1.0) {
            if (auto hidden = Hide(world, waves_[index]); !hidden) {
                return hidden;
            }

            continue;
        }

        SkyCarrierPose pose;
        pose.location = jet.location;
        pose.rotation = camera.rotation.ToQuaternion();
        // 빠르게 터져 나와 느려지고, 퍼질수록 약해진다.
        const double left = 1.0 - age;
        const double radius = far * rocks::math::Lerp(wave.to, wave.from, left * left);
        const double strength = left * rocks::math::SmoothStep(0.0, 0.08, age);
        auto drawn = Draw(world, waves_[index], pose, rocks::Vec3d(1.0, radius, radius));
        if (drawn) {
            drawn = SetScalar(world, material.Value(), shift_,
                              rocks::math::Min(far * wave.shift, radius * WaveReach) * strength);
        }

        if (drawn) {
            drawn = SetScalar(world, material.Value(), mist_, wave.mist * strength);
        }

        if (!drawn) {
            return drawn;
        }
    }

    if (!vapor_.IsNull()) {
        const auto material = SkyCarrierMeshMaterial(world, vapor_, 0);
        if (!material) {
            return rocks::Result<void>::Failure(material.Error());
        }

        rocks::Result<void> drawn = rocks::Result<void>::Success();
        if (since < VaporStart || since >= VaporEnd) {
            drawn = Hide(world, vapor_);
        } else {
            SkyCarrierPose pose = jet;
            pose.location =
                pose.location + pose.rotation.RotateVector(rocks::Vec3d(VaporAhead, 0.0, 0.0));
            const double gone = rocks::math::SmoothStep(VaporPeak, VaporEnd, since);
            const double grown = 1.0 + VaporGrowth * (since - VaporStart) / (VaporEnd - VaporStart);
            drawn = Draw(world, vapor_, pose,
                         rocks::Vec3d(VaporLength, VaporRadius, VaporRadius) * grown);
            if (drawn) {
                drawn =
                    SetScalar(world, material.Value(), amount_,
                              VaporDensity * rocks::math::SmoothStep(VaporStart, VaporPeak, since) *
                                  (1.0 - gone));
            }
        }

        if (!drawn) {
            return drawn;
        }
    }

    const double strength =
        FlameStrength * (1.0 + BurnerGlow * SkyCarrierBurnerAt(rocks::math::Max(seconds, 0.0)));
    for (rocks::usize index = 0; index < flameCount_; ++index) {
        const auto material = SkyCarrierMeshMaterial(world, flames_[index], 0);
        if (!material) {
            return rocks::Result<void>::Failure(material.Error());
        }

        if (auto lit = SetScalar(world, material.Value(), strength_, strength); !lit) {
            return lit;
        }
    }

    return rocks::Result<void>::Success();
}

} // namespace sandbox
