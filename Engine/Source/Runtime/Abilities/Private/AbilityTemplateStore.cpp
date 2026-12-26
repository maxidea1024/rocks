#include "AbilityTemplateStore.h"

#include "AbilityWorldState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilityInputMap.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/IAbilityCueSink.h>
#include <Abilities/TagEffectTable.generated.h>
#include <Abilities/TagEffectTable.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Task/TaskLane.h>

namespace rocks::detail {

namespace {

// 사본을 만드는 에셋 한 종류다.
struct TemplateAssetKind {
    decltype(&BuildAbilityTemplateSet) build = nullptr;
    // 로그에 적는 이름이다.
    const char* name = nullptr;
};

TemplateAssetKind TemplateAssetKindOf(TypeId type) noexcept {
    if (type == TypeIdOf<AbilityDefinition>()) {
        return {&BuildAbilityDefinitionTemplateSet, "Ability Definition"};
    }

    if (type == TypeIdOf<AbilityInputMap>()) {
        return {&BuildAbilityInputMapTemplateSet, "Ability Input Map"};
    }

    if (type == TypeIdOf<AbilityKit>()) {
        return {&BuildAbilityKitTemplateSet, "Ability Kit"};
    }

    if (type == TypeIdOf<TagEffectTable>()) {
        return {&BuildTagEffectTemplateSet, "Tag Effect Table"};
    }

    return {&BuildAbilityTemplateSet, "Ability Effect"};
}

void PreloadCuesOf(const AbilityTemplateSet& templates, IAbilityCueSink& sink) noexcept {
    if (!templates.CueTags().IsEmpty()) {
        sink.PreloadCues(templates.CueTags());
    }
}

} // namespace

AbilityTemplateStore::AbilityTemplateStore(const AbilityWorldState& world,
                                           Allocator& allocator) noexcept
    : world_(&world), allocator_(&allocator), entries_(allocator) {
}

AbilityTemplateStore::~AbilityTemplateStore() {
    Close();
}

Result<void> AbilityTemplateStore::Open(const tags::TagDictionary* dictionary) noexcept {
    auto inbox = SharedPtr<Inbox>::TryMake(*allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->store = this;
    dictionary_ = dictionary;
    return Result<void>::Success();
}

Result<void> AbilityTemplateStore::BindManager(AssetManager& manager) noexcept {
    if (manager_ != nullptr && manager_ != &manager) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    manager_ = &manager;
    return Result<void>::Success();
}

void AbilityTemplateStore::Close() noexcept {
    if (!inbox_) {
        return;
    }

    inbox_->store = nullptr;
    inbox_.Reset();
    // 함수가 쥔 것이 사라지면서 이 store를 다시 부를 수 있다. 그때는 이미 닫혀 있다.
    HashMap<AssetId, Entry, SeededHash<AssetId>> entries = Move(entries_);
    entries_.Clear();
    entries.ForEach([](const AssetId&, Entry& entry) noexcept {
        const SharedPtr<AbilityTemplateLoad> load = entry.load.Lock();
        if (load && !load->finished) {
            load->finished = true;
            load->error = ErrorCode::ShuttingDown;
            load->ticket = LoadTicket{};
            const Array<WeakPtr<AbilityTemplateWaiter>> waiters = Move(load->waiters);
            for (const WeakPtr<AbilityTemplateWaiter>& weak : waiters) {
                if (const SharedPtr<AbilityTemplateWaiter> waiter = weak.Lock()) {
                    const AbilityTemplateLease::Finished dropped = Move(waiter->function);
                }
            }
        }
    });
}

SharedPtr<const AbilityTemplateSet> AbilityTemplateStore::Find(AssetId asset,
                                                               TypeId type) const noexcept {
    const Entry* const entry = entries_.Find(asset);
    return entry != nullptr && entry->type == type ? entry->templates.Lock()
                                                   : SharedPtr<const AbilityTemplateSet>{};
}

SharedPtr<const AbilityTemplateSet>
AbilityTemplateStore::NewestOf(const AbilityTemplateSet& templates) const noexcept {
    SharedPtr<const AbilityTemplateSet> newest;
    // 바꾼 적이 없으면 모두 가장 새것이다. 게임에서는 늘 그렇다.
    if (replacements_ != 0) {
        entries_.ForEach([&](const AssetId&, const Entry& entry) noexcept {
            if (entry.IsOlder(templates)) {
                newest = entry.templates.Lock();
            }
        });
    }

    return newest;
}

void AbilityTemplateStore::PreloadCues(IAbilityCueSink& sink) const noexcept {
    entries_.ForEach([&](const AssetId&, const Entry& entry) noexcept {
        if (const SharedPtr<const AbilityTemplateSet> live = entry.templates.Lock()) {
            PreloadCuesOf(*live, sink);
        }
    });
}

Result<AbilityTemplateLease> AbilityTemplateStore::Load(AssetId asset, TypeId type) noexcept {
    using Loaded = Result<AbilityTemplateLease>;
    if (asset.IsNull()) {
        return Loaded::Failure(ErrorCode::InvalidArgument);
    }

    if (!inbox_) {
        return Loaded::Failure(ErrorCode::ShuttingDown);
    }

    if (manager_ == nullptr || dictionary_ == nullptr) {
        return Loaded::Failure(ErrorCode::Unsupported);
    }

    if (Entry* const known = entries_.Find(asset)) {
        // 실패한 읽기는 다시 읽는다.
        SharedPtr<AbilityTemplateLoad> load = known->load.Lock();
        const bool isFailed = load && load->error != ErrorCode::None;
        if (known->type != type && known->IsLive() && !isFailed) {
            return Loaded::Failure(ErrorCode::TypeMismatch);
        }

        if (load && !isFailed) {
            return Loaded::Success(AbilityTemplateLease(Move(load), *allocator_));
        }
    }

    auto made = SharedPtr<AbilityTemplateLoad>::TryMake(*allocator_, asset, type, *allocator_);
    if (!made) {
        return Loaded::Failure(made.Error());
    }

    // 아무도 쥐지 않은 줄을 치운다. 목록은 쓰이는 에셋의 수만큼만 남는다.
    (void)entries_.EraseIf(
        [](const AssetId&, const Entry& entry) noexcept { return !entry.IsLive(); });
    auto added = entries_.FindOrAdd(asset, Entry(*allocator_));
    if (!added) {
        return Loaded::Failure(added.Error());
    }

    Entry& entry = *added.Value().value;
    SharedPtr<AbilityTemplateLoad> load = Move(made.Value());
    if (SharedPtr<const AbilityTemplateSet> live = entry.templates.Lock()) {
        load->templates = Move(live);
        load->finished = true;
    } else {
        // 읽는 동안 다시 저장하면 다 읽은 뒤에 알아챈다.
        entry.watch.Note(*manager_, asset);
        if (auto requested = Request(load); !requested) {
            return Loaded::Failure(requested.Error());
        }
    }

    entry.type = type;
    entry.load = WeakPtr<AbilityTemplateLoad>(load);
    return Loaded::Success(AbilityTemplateLease(Move(load), *allocator_));
}

Result<void> AbilityTemplateStore::Request(const SharedPtr<AbilityTemplateLoad>& load) noexcept {
    AssetRequest request;
    request.id = load->asset;
    request.expectedType = load->type;
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    // lease를 모두 놓으면 load가 사라지고, 그때 온 답은 버린다.
    auto callback = AssetReadyCallback::TryCreate(
        *allocator_, [inbox = inbox_, weak = WeakPtr<AbilityTemplateLoad>(load)](
                         Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            const SharedPtr<AbilityTemplateLoad> live = weak.Lock();
            if (inbox->store != nullptr && live && !live->finished) {
                inbox->store->OnLoaded(*live, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto waiting = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        return waiting;
    }

    load->ticket = Move(ticket.Value());
    return Result<void>::Success();
}

Result<SharedPtr<const AbilityTemplateSet>>
AbilityTemplateStore::Build(TypeId type, const AssetLease& lease) noexcept {
    using Built = Result<SharedPtr<const AbilityTemplateSet>>;
    SharedPtr<const AbilityTemplateSet> templates;
    ErrorCode error = ErrorCode::None;
    auto opened = manager_->With(lease, [&](ObjectHandle asset) noexcept {
        ObjectRegistry& assets = manager_->Registry();
        auto built = TemplateAssetKindOf(type).build(assets, assets.OwnerAccess(), asset,
                                                     *dictionary_, *allocator_, manager_);
        if (built) {
            templates = Move(built.Value());
        } else {
            error = built.Error();
        }
    });
    if (!opened) {
        return Built::Failure(opened.Error());
    }

    return error == ErrorCode::None ? Built::Success(Move(templates)) : Built::Failure(error);
}

void AbilityTemplateStore::OnLoaded(AbilityTemplateLoad& load, Result<AssetLease> lease) noexcept {
    // 아래에서 부르는 함수가 World를 끝내면 이 객체가 사라진다.
    const SharedPtr<Inbox> inbox = inbox_;
    auto built = lease ? Build(load.type, lease.Value())
                       : Result<SharedPtr<const AbilityTemplateSet>>::Failure(lease.Error());
    if (built) {
        load.templates = Move(built.Value());
        if (Entry* const entry = entries_.Find(load.asset)) {
            entry->templates = WeakPtr<const AbilityTemplateSet>(load.templates);
            if (manager_->CanRefreshAssets()) {
                entry->lease = Move(lease.Value());
                recheck_ = true;
            }
        }

        // 기다리던 함수가 바로 신호를 보낼 수 있으므로 먼저 알린다.
        if (world_->cueSink != nullptr) {
            PreloadCuesOf(*load.templates, *world_->cueSink);
        }
    } else {
        load.error = built.Error();
        Log::Error(LogAbilities, "{Type} {Asset} could not be loaded: {Error}",
                   TemplateAssetKindOf(load.type).name, load.asset, ErrorCodeName(load.error));
    }

    Finish(load, inbox);
}

void AbilityTemplateStore::Finish(AbilityTemplateLoad& load,
                                  const SharedPtr<Inbox>& inbox) noexcept {
    load.finished = true;
    load.ticket = LoadTicket{};
    const ErrorCode error = load.error;
    // 부른 함수가 마지막 lease를 놓을 수 있으므로 load를 더 보지 않는다.
    const Array<WeakPtr<AbilityTemplateWaiter>> waiters = Move(load.waiters);
    for (const WeakPtr<AbilityTemplateWaiter>& weak : waiters) {
        if (const SharedPtr<AbilityTemplateWaiter> waiter = weak.Lock()) {
            AbilityTemplateLease::Finished function = Move(waiter->function);
            if (inbox->store != nullptr) {
                function(error);
            }
        }
    }
}

// --- 다시 저장한 에셋(3.7절) ---

void AbilityTemplateStore::Update() noexcept {
    if (!inbox_ || manager_ == nullptr || !manager_->CanRefreshAssets()) {
        return;
    }

    // 쥔 에셋도 함께 놓는다.
    (void)entries_.EraseIf(
        [](const AssetId&, const Entry& entry) noexcept { return !entry.IsLive(); });
    entries_.ForEach([](const AssetId&, Entry& entry) noexcept {
        if (entry.kept && !entry.HasOlder()) {
            entry.older.Clear();
            entry.kept.Reset();
        }
    });

    const uint64 completed = manager_->CompletedRefreshes();
    if (completed == seenRefreshes_ && !recheck_) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    entries_.ForEach([this](const AssetId& asset, Entry& entry) noexcept {
        // 처음 읽는 중이거나 처음부터 읽지 못한 것은 바꿀 사본이 없다.
        const bool failed = entry.nextSerial == 0 && entry.nextFailed;
        if (!entry.templates.IsExpired() && entry.watch.NeedsRequest(*manager_, asset, failed)) {
            RequestNext(asset, entry);
        }
    });
}

void AbilityTemplateStore::RequestNext(AssetId asset, Entry& entry) noexcept {
    entry.watch.Note(*manager_, asset);
    entry.nextFailed = false;
    entry.nextSerial = ++lastSerial_;
    auto ticket = RequestNextTicket(asset, entry);
    if (!ticket) {
        FailNext(asset, entry, ticket.Error());
        return;
    }

    entry.nextTicket = Move(ticket.Value());
}

Result<LoadTicket> AbilityTemplateStore::RequestNextTicket(AssetId asset,
                                                           const Entry& entry) noexcept {
    AssetRequest request;
    request.id = asset;
    request.expectedType = entry.type;
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return ticket;
    }

    auto callback = AssetReadyCallback::TryCreate(
        *allocator_, [inbox = inbox_, asset, serial = entry.nextSerial](
                         Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->store != nullptr) {
                inbox->store->OnNextLoaded(asset, serial, Move(lease));
            }
        });
    if (!callback) {
        return Result<LoadTicket>::Failure(callback.Error());
    }

    auto waiting = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
    return waiting ? Move(ticket) : Result<LoadTicket>::Failure(waiting.Error());
}

void AbilityTemplateStore::OnNextLoaded(AssetId asset, uint64 serial,
                                        Result<AssetLease> lease) noexcept {
    Entry* const entry = entries_.Find(asset);
    // 뒤에 또 저장했거나, 그사이 사본을 쥔 것이 모두 사라졌다.
    if (entry == nullptr || entry->nextSerial != serial) {
        return;
    }

    recheck_ = true;
    const Result<void> replaced =
        lease ? Replace(*entry, Move(lease.Value())) : Result<void>::Failure(lease.Error());
    if (!replaced) {
        FailNext(asset, *entry, replaced.Error());
        return;
    }

    entry->nextSerial = 0;
    entry->nextTicket = LoadTicket{};
}

Result<void> AbilityTemplateStore::Replace(Entry& entry, AssetLease&& lease) noexcept {
    const SharedPtr<const AbilityTemplateSet> previous = entry.templates.Lock();
    if (!previous) {
        return Result<void>::Success();
    }

    auto built = Build(entry.type, lease);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    if (auto noted = entry.older.TryPushBack(WeakPtr<const AbilityTemplateSet>(previous)); !noted) {
        return noted;
    }

    entry.templates = WeakPtr<const AbilityTemplateSet>(built.Value());
    entry.lease = Move(lease);
    if (const SharedPtr<AbilityTemplateLoad> load = entry.load.Lock(); load && load->IsReady()) {
        load->templates = built.Value();
    }

    entry.kept = Move(built.Value());
    ++replacements_;
    if (world_->cueSink != nullptr) {
        PreloadCuesOf(*entry.kept, *world_->cueSink);
    }

    return Result<void>::Success();
}

void AbilityTemplateStore::FailNext(AssetId asset, Entry& entry, ErrorCode error) noexcept {
    entry.nextSerial = 0;
    entry.nextTicket = LoadTicket{};
    entry.nextFailed = true;
    Log::Error(LogAbilities,
               "The new version of {Type} {Asset} could not be loaded: {Error}. The previous "
               "version stays in use",
               TemplateAssetKindOf(entry.type).name, asset, ErrorCodeName(error));
}

} // namespace rocks::detail
