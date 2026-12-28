#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogLevelInstanceActor{"LevelAssets"};

} // namespace

LevelInstanceActor::LevelInstanceActor(Allocator& allocator) noexcept
    : Actor(allocator), level(allocator) {
}

LevelInstanceActor::~LevelInstanceActor() noexcept = default;

void LevelInstanceActor::OnFrameworkComponentsRegistered() noexcept {
    if (!HasWorld()) {
        return;
    }

    // Game·Tryout World만 읽는다(16.42.3절 I6 — 편집 World 표시·제자리 편집은 Strata, Preview·
    // Inactive World는 실행하지 않는다).
    World& world = GetWorld();
    if (!WorldSubsystemGameOnly(&world)) {
        return;
    }

    auto* instances = world.GetSubsystem<LevelInstanceSubsystem>();
    if (instances == nullptr) {
        Log::Error(LogLevelInstanceActor,
                   "Level instance {Actor} cannot load its level: the world has no "
                   "LevelInstanceSubsystem (add LevelInstanceSubsystem::Type() to the world "
                   "subsystems)",
                   world.GetEntityId(Handle()));
        return;
    }

    instances->Register(Handle());
}

void LevelInstanceActor::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* instances = GetWorld().GetSubsystem<LevelInstanceSubsystem>()) {
        instances->Unregister(Handle());
    }
}

void LevelInstanceActor::SetSource(const LevelInstanceSource& source) noexcept {
    source_ = source;
    ROCKS_NET_DIRTY(source_);
}

void LevelInstanceActor::OnSourceReplicated() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* instances = GetWorld().GetSubsystem<LevelInstanceSubsystem>()) {
        instances->OnSourceReceived(Handle());
    }
}

} // namespace rocks
