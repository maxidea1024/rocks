#include "AbilityCueLibrary.h"
#include "AbilityCuePlayer.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <AbilityCues/AbilityCueSubsystem.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/FindAssetManager.h>
#include <Object/ObjectAccessContext.h>
#include <Tags/TagIdSet.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AbilityCueSubsystem)

namespace rocks {

namespace {

uint32 RemapCueHandles(void* player, ActorRegenerationRemap remap, void* user) noexcept {
    return static_cast<detail::AbilityCuePlayer*>(player)->RemapHandles(remap, user);
}

} // namespace

WorldSubsystemType AbilityCueSubsystem::Type() noexcept {
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<AbilityWorldSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AbilityCueSubsystem>();
    type.name = "AbilityCueSubsystem";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto made = UniquePtr<AbilityCueSubsystem>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<WorldSubsystem>>::Success(
                          UniquePtr<WorldSubsystem>(Move(made.Value())))
                    : Result<UniquePtr<WorldSubsystem>>::Failure(made.Error());
    };
    type.dependencies = dependencies;
    // 능력 체계가 있는 World에만 만든다.
    type.shouldCreate = AbilityWorldSubsystem::Type().shouldCreate;
    return type;
}

AbilityCueSubsystem::AbilityCueSubsystem(Allocator& allocator) noexcept : allocator_(&allocator) {
}

AbilityCueSubsystem::~AbilityCueSubsystem() = default;

Result<void> AbilityCueSubsystem::Initialize(World& world) noexcept {
    auto library = UniquePtr<detail::AbilityCueLibrary>::TryMake(*allocator_, *allocator_);
    if (!library) {
        return Result<void>::Failure(library.Error());
    }

    auto player = UniquePtr<detail::AbilityCuePlayer>::TryMake(*allocator_, world.RandomSeedOf({}),
                                                               *allocator_);
    if (!player) {
        return Result<void>::Failure(player.Error());
    }

    library_ = Move(library.Value());
    player_ = Move(player.Value());
    dictionary_ = world.Tags();
    AssetManager* const manager = FindAssetManager(world);
    if (manager != nullptr && dictionary_ != nullptr) {
        if (auto bound = BindManager(*manager); !bound) {
            return bound;
        }
    }

    if (auto listening = world.AddRegenerationHandleListener(&RemapCueHandles, player_.Get());
        !listening) {
        return listening;
    }

    auto connected = world.GetSubsystem<AbilityWorldSubsystem>()->SetCueSink(*this);
    if (!connected) {
        Close(world);
    }

    return connected;
}

void AbilityCueSubsystem::OnWorldEndPlay(World& world) noexcept {
    // World가 다시 시작할 수 있으므로 신호는 계속 받는다. 에셋은 Deinitialize가 놓는다.
    if (player_) {
        const ObjectAccessScope scope(world.Access());
        player_->Close(world);
    }
}

void AbilityCueSubsystem::Deinitialize(World& world) noexcept {
    Close(world);
}

// 켜 둔 것을 끄고 에셋을 놓는다. 다시 불러도 된다.
void AbilityCueSubsystem::Close(World& world) noexcept {
    if (closed_ || !player_) {
        return;
    }

    closed_ = true;
    world.GetSubsystem<AbilityWorldSubsystem>()->ClearCueSink(*this);
    (void)world.RemoveRegenerationHandleListener(&RemapCueHandles, player_.Get());
    const ObjectAccessScope scope(world.Access());
    player_->Close(world);
    library_->Close();
}

Result<void> AbilityCueSubsystem::BindManager(AssetManager& manager) noexcept {
    if (closed_ || !library_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    return dictionary_ != nullptr ? library_->Open(*dictionary_, manager)
                                  : Result<void>::Failure(ErrorCode::Unsupported);
}

bool AbilityCueSubsystem::IsLoadingCues() const noexcept {
    return library_ && library_->IsLoading();
}

void AbilityCueSubsystem::HandleCue(World& world, const AbilityCueNotice& notice) noexcept {
    player_->Add(world, notice);
}

void AbilityCueSubsystem::PreloadCues(const tags::TagIdSet& tags) noexcept {
    if (closed_ || !library_ || dictionary_ == nullptr) {
        return;
    }

    // 태그의 번호는 사전마다 다르다.
    if (&tags.Dictionary() != dictionary_) {
        Log::Error(LogAbilities,
                   "Ability cues were not read ahead: the tags are from another dictionary");
        return;
    }

    library_->Preload(tags.Tags());
}

void AbilityCueSubsystem::FinishActor(ObjectHandle actor) noexcept {
    if (player_) {
        player_->FinishActor(actor);
    }
}

void AbilityCueSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    library_->Update();
    if (context.paused) {
        return;
    }

    const ObjectAccessScope scope(world.Access());
    player_->Tick(world, *library_);
}

} // namespace rocks
