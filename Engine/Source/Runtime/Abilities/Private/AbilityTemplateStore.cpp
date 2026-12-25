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
    auto entry = entries_.FindOrAdd(asset);
    if (!entry) {
        return Loaded::Failure(entry.Error());
    }

    SharedPtr<AbilityTemplateLoad> load = Move(made.Value());
    if (SharedPtr<const AbilityTemplateSet> live = entry.Value().value->templates.Lock()) {
        load->templates = Move(live);
        load->finished = true;
    } else if (auto requested = Request(load); !requested) {
        return Loaded::Failure(requested.Error());
    }

    entry.Value().value->type = type;
    entry.Value().value->load = WeakPtr<AbilityTemplateLoad>(load);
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

} // namespace rocks::detail
