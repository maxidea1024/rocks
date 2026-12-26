#include "../AiLog.h"

#include <Ai/Eqs/EqsTestPawn.h>
#include <Ai/Eqs/EqsTestSubsystem.h>
#include <Base/Compiler.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Platform/Atomics.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr const char* EqsTestPawnCollisionProfile = "NoCollision";

} // namespace

EqsTestPawn::EqsTestPawn(Allocator& allocator) noexcept
    : Character(allocator), queryTemplate(allocator), queryConfig(allocator) {
}

EqsTestPawn::~EqsTestPawn() noexcept = default;

Result<void> EqsTestPawn::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto capsule =
            context.With(&EqsTestPawn::capsuleComponent,
                         [](CapsuleComponent& value) noexcept {
                             return value.SetCollisionProfileName(EqsTestPawnCollisionProfile);
                         });
        !capsule) {
        return capsule;
    }

    return context.With(&EqsTestPawn::characterMovement,
                        [](CharacterMovementComponent& movement) noexcept {
                            CharacterMovementSettings settings = movement.Settings();
                            settings.defaultLandMovementMode = MovementMode::None;
                            return movement.SetSettings(settings);
                        });
}

#if ROCKS_WITH_EDITOR_DATA
AssetId EqsTestPawn::RootEditorSprite() const noexcept {
    return editor_sprites::Actor;
}
#endif

void EqsTestPawn::OnFrameworkComponentsRegistered() noexcept {
    // 돌릴 수 없는 종류의 World(비활성 World)에는 Subsystem이 없는 것이 맞다.
    if (!HasWorld() || !WorldSubsystemWithPreview(&GetWorld())) {
        return;
    }

    if (auto* tests = GetWorld().GetSubsystem<EqsTestSubsystem>()) {
        tests->Register(Handle());
        return;
    }

    // 라이트를 굽는 도구처럼 Subsystem 없이 레벨을 여는 호스트도 있어 처음 한 번만 남긴다.
    static uint32 reported = 0;
    if (platform::AtomicExchange(&reported, 1u) == 0) {
        Log::Warning(LogEqs,
                     "EQS test pawn {Actor} can't run its query: the world has no EqsTestSubsystem",
                     GetWorld().GetEntityId(Handle()));
    }
}

void EqsTestPawn::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* tests = GetWorld().GetSubsystem<EqsTestSubsystem>()) {
        tests->Unregister(Handle());
    }
}

} // namespace rocks
