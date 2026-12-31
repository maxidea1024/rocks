#include "SkyCarrierValley.h"

#include "SandboxView.h"
#include "SkyCarrierSpawn.h"
#include "SkyCarrierTour.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionCaptureComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

constexpr rocks::LogCategory LogSkyCarrierValley{"Sandbox.Showcase"};

constexpr rocks::StringView ValleyPath = "/Game/SkyCarrier/Maps/L_Valley";

// 활공보다 이만큼(초) 먼저 보이기 시작한다. 골짜기는 항모의 구름 바다 아래에 가려 있다.
constexpr double LeadSeconds = 5.0;
// 구름 바다에 가린 동안 한 프레임에 보이거나 숨기는 액터 수다.
constexpr rocks::usize PartsPerFrame = 12;
// 자유 이동 중에 하늘을 바꾸는 카메라 높이(월드 cm)다. 항모의 구름 바다가 이 위에 있다.
constexpr double ValleySkyBelow = 120000.0;

} // namespace

SkyCarrierValley::SkyCarrierValley(rocks::Allocator& allocator) noexcept
    : Actor(allocator), parts_(allocator), air_(allocator) {
    PrimaryTick().tick = true;
    // 카메라가 이번 프레임의 자리에 놓인 뒤다.
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

void SkyCarrierValley::OnTick(const rocks::TickContext&) noexcept {
    Collect();
    const double seconds = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool flying = seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds);
    const bool roaming = !SkyCarrierTourActiveIn(GetWorld(), tour_);
    const bool gliding = roaming || (flying && leg == SkyCarrierSortieLeg::Glide);
    const bool soon = flying && leg == SkyCarrierSortieLeg::Launch &&
                      legSeconds > SkyCarrierLaunchSeconds - LeadSeconds;
    if ((gliding || soon) != shown_) {
        shown_ = gliding || soon;
        done_ = 0;
    }

    Advance(gliding ? parts_.Size() : PartsPerFrame);
    bool below = gliding;
    if (LocalView view; roaming) {
        below = FindLocalView(GetWorld(), view) && view.camera.location.z < ValleySkyBelow;
    }

    SetSky(below ? SkyCarrierSkyKind::Valley : SkyCarrierSkyKind::Ship);
    ShowAir(below);
}

void SkyCarrierValley::Collect() noexcept {
    const auto* instances = GetWorld().GetSubsystem<rocks::LevelInstanceSubsystem>();
    const rocks::ObjectHandle level =
        instances != nullptr ? instances->GetLoadedLevel(instance_) : rocks::ObjectHandle{};
    if (level == level_) {
        return;
    }

    level_ = level;
    parts_.Clear();
    air_.Clear();
    done_ = 0;
    // 막 읽은 레벨은 보인다.
    shown_ = true;
    airShown_ = true;
    if (level_.IsNull()) {
        return;
    }

    rocks::World& world = GetWorld();
    world.ForEachActor([this, &world](rocks::ObjectHandle actor) noexcept {
        auto owner = world.With<rocks::Actor>(
            actor, [](const rocks::Actor& value) noexcept { return value.GetLevel(); });
        if (!owner || owner.Value() != level_) {
            return;
        }

        const bool air = !world.FindComponent<rocks::HeightFogComponent>(actor).IsNull() ||
                         !world.FindComponent<rocks::ReflectionCaptureComponent>(actor).IsNull();
        if (!(air ? air_ : parts_).TryPushBack(actor)) {
            Report("list the actors of its valley", rocks::ErrorCode::OutOfMemory);
        }
    });
    done_ = parts_.Size();
    rocks::Log::Info(LogSkyCarrierValley,
                     "The valley of the sky carrier demo is loaded: {Count} "
                     "actors",
                     parts_.Size() + air_.Size());
}

void SkyCarrierValley::SetSky(SkyCarrierSkyKind kind) noexcept {
    if (kind == skyKind_) {
        return;
    }

    skyKind_ = kind;
    if (auto set = SetSkyCarrierSky(GetWorld(), sky_, kind); !set) {
        Report("change its sky", set.Error());
    }
}

void SkyCarrierValley::ShowAir(bool shown) noexcept {
    if (shown == airShown_) {
        return;
    }

    airShown_ = shown;
    for (const rocks::ObjectHandle& actor : air_) {
        Show(actor, shown);
    }
}

void SkyCarrierValley::Advance(rocks::usize count) noexcept {
    const rocks::usize end = rocks::math::Min(parts_.Size(), done_ + count);
    for (; done_ < end; ++done_) {
        Show(parts_[done_], shown_);
    }
}

void SkyCarrierValley::Show(rocks::ObjectHandle actor, bool shown) noexcept {
    auto changed = GetWorld().With<rocks::Actor>(actor, [shown](rocks::Actor& value) noexcept {
        return value.SetActorHiddenInGame(!shown);
    });
    if (!changed) {
        Report("show its valley", changed.Error());
    }
}

void SkyCarrierValley::Report(const char* action, rocks::ErrorCode error) noexcept {
    if (!failed_) {
        rocks::Log::Error(LogSkyCarrierValley, "The sky carrier demo could not {Action} ({Error})",
                          action, rocks::ErrorCodeName(error));
        failed_ = true;
    }
}

rocks::Result<void> SpawnSkyCarrierValley(rocks::World& world, const rocks::AssetManager& manager,
                                          rocks::ObjectHandle tour,
                                          const SkyCarrierSkyParts& sky) noexcept {
    const rocks::AssetId level = sky_carrier::FindAsset(manager, ValleyPath);
    if (level.IsNull()) {
        return rocks::Result<void>::Success();
    }

    auto instance = world.SpawnActorDeferred<rocks::LevelInstanceActor>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!instance) {
        return rocks::Result<void>::Failure(instance.Error());
    }

    auto set = world.With<rocks::LevelInstanceActor>(
        instance.Value(),
        [&level](rocks::LevelInstanceActor& value) noexcept { value.level.asset = level; });
    if (!set) {
        return rocks::Result<void>::Failure(set.Error());
    }

    if (auto finished = world.FinishSpawning(instance.Value()); !finished) {
        return finished;
    }

    auto valley = world.SpawnActorDeferred<SkyCarrierValley>();
    if (!valley) {
        return rocks::Result<void>::Failure(valley.Error());
    }

    set = world.With<SkyCarrierValley>(valley.Value(), [&](SkyCarrierValley& value) noexcept {
        value.Setup(tour, instance.Value(), sky);
    });
    if (!set) {
        return rocks::Result<void>::Failure(set.Error());
    }

    return world.FinishSpawning(valley.Value());
}

} // namespace sandbox
