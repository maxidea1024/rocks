#include "AddInputContextsRun.h"
#include "GameFeaturesLog.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/InputAssetAccess.h>
#include <World/World.h>

namespace rocks::detail {

Result<void>
AddInputContextsRun::Prepare(StringView feature,
                             Span<const GameFeatureInputContextEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    for (const GameFeatureInputContextEntry& entry : entries) {
        const Entry copy{entry.context.asset, entry.priority, entry.registerWithSettings};
        if (auto kept = entries_.TryPushBack(copy); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<bool> AddInputContextsRun::Give(PlayerController& player, const Entry& entry,
                                       AssetId& given) noexcept {
    // GameFeatureSubsystem의 필수 의존이라 언제나 있다.
    AssetManager& assets = engine_.GetSubsystem<EngineAssetsSubsystem>()->Manager();
    // bundle이 Client라 Loaded에서 이미 메모리에 있다.
    auto lease = assets.AcquireResidentLease(entry.context);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    given = lease.Value().Asset();
    if (player.HasInputContext(given)) {
        input::InputContextBundle bundle(allocator_);
        if (auto read = input::CollectInputContext(assets, lease.Value(), bundle); !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (bundle.data.registrationTracking !=
            input::ContextRegistrationTracking::CountRegistrations) {
            return Result<bool>::Success(false);
        }
    }

    input::ContextOptions options;
    options.notifyUserSettings = entry.registerWithSettings;
    if (auto added = player.AddInputContext(assets, Move(lease.Value()), entry.priority, options);
        !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

void AddInputContextsRun::OnPlayerJoined(GameFeatureInstance&, World& world,
                                         ObjectHandle playerController) noexcept {
    // 나간 플레이어의 기록을 지운다. 컨텍스트는 PlayerController와 함께 사라졌다.
    for (usize index = added_.Size(); index-- > 0;) {
        if (added_[index].world == &world && !world.HasActor(added_[index].controller)) {
            (void)added_.TryRemoveAt(index);
        }
    }

    auto done = world.With<PlayerController>(
        playerController, [&](PlayerController& player) noexcept -> Result<void> {
            if (!player.IsLocalController()) {
                return Result<void>::Success();
            }

            // 넣고 나서 적지 못하는 일이 없게 자리를 먼저 잡는다.
            if (auto reserved = added_.TryReserve(added_.Size() + entries_.Size()); !reserved) {
                return reserved;
            }

            for (usize index = 0; index < entries_.Size(); ++index) {
                const Entry& entry = entries_[index];
                AssetId given;
                auto gave = Give(player, entry, given);
                if (!gave) {
                    Log::Error(LogGameFeatures,
                               "{Feature}: input context entry {Entry} could not be added to a "
                               "player ({Error})",
                               feature_.View(), index, ErrorCodeName(gave.Error()));
                } else if (!gave.Value()) {
                    Log::Warning(LogGameFeatures,
                                 "{Feature}: input context entry {Entry} was not added because the "
                                 "player already has the context; set its registration tracking "
                                 "mode to Count Registrations to share it",
                                 feature_.View(), index);
                } else {
                    (void)added_.TryPushBack(
                        Added{&world, playerController, given, entry.registerWithSettings});
                }
            }

            return Result<void>::Success();
        });
    if (!done) {
        Log::Error(LogGameFeatures,
                   "{Feature}: input contexts could not be added to a player ({Error})",
                   feature_.View(), ErrorCodeName(done.Error()));
    }
}

void AddInputContextsRun::OnWorldRemoved(GameFeatureInstance&, World& world) noexcept {
    for (usize index = added_.Size(); index-- > 0;) {
        if (added_[index].world != &world) {
            continue;
        }

        const Added added = added_[index];
        (void)added_.TryRemoveAt(index);
        input::ContextOptions options;
        options.notifyUserSettings = added.registerWithSettings;
        // 이미 사라진 플레이어와 게임이 먼저 뺀 컨텍스트는 할 일이 없다.
        (void)world.With<PlayerController>(
            added.controller, [&](PlayerController& player) noexcept {
                (void)player.RemoveInputContext(added.context, options);
            });
    }
}

} // namespace rocks::detail
