#include "AbilityCueLibrary.h"

#include <Abilities/AbilitiesLog.h>
#include <AbilityCues/AbilityCue.generated.h>
#include <AbilityCues/AbilityCue.h>
#include <AbilityCues/AbilityCueIssue.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>
#include <Task/TaskLane.h>

namespace rocks::detail {

namespace {

// 연출 에셋의 이펙트와 소리가 드는 bundle이다.
constexpr StringView CueAssetsBundle = "Cue";

void LogCueIssues(AssetId asset, const Array<AbilityCueIssue>& issues) noexcept {
    for (const AbilityCueIssue& issue : issues) {
        Log::Error(LogAbilities, "Ability cue {Asset} cannot be used: {Problem} ({List} {Element})",
                   asset,
                   issue.problem != nullptr ? issue.problem : DescribeAbilityCueIssue(issue.kind),
                   DescribeAbilityCueList(issue.list), issue.element);
    }
}

} // namespace

AbilityCueLibrary::AbilityCueLibrary(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), byTag_(allocator), wanted_(allocator) {
}

AbilityCueLibrary::~AbilityCueLibrary() {
    Close();
}

Result<void> AbilityCueLibrary::Open(const tags::TagDictionary& dictionary,
                                     AssetManager& manager) noexcept {
    if (IsOpen()) {
        return manager_ == &manager ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    dictionary_ = &dictionary;
    manager_ = &manager;
    auto started = Start(manager);
    if (!started) {
        Close();
    }

    return started;
}

Result<void> AbilityCueLibrary::Start(AssetManager& manager) noexcept {
    Array<AssetId> assets(*allocator_);
    if (auto listed = manager.ListPrimaryAssets(TypeIdOf<AbilityCue>(), assets); !listed) {
        return listed;
    }

    if (auto reserved = entries_.TryReserve(assets.Size()); !reserved) {
        return reserved;
    }

    for (const AssetId asset : assets) {
        auto entry = entries_.TryEmplaceBack(*allocator_);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        entry.Value()->asset = asset;
    }

    auto inbox = SharedPtr<Inbox>::TryMake(*allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->library = this;
    left_ = entries_.Size();
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (auto requested = Request(index); !requested) {
            OnLoaded(index, Result<AssetLease>::Failure(requested.Error()));
        }
    }

    return Result<void>::Success();
}

void AbilityCueLibrary::Close() noexcept {
    if (inbox_) {
        inbox_->library = nullptr;
        inbox_.Reset();
    }

    byTag_.Clear();
    entries_.Clear();
    left_ = 0;
    loadingAssets_ = 0;
    manager_ = nullptr;
}

// --- 읽기 ---

Result<void> AbilityCueLibrary::Request(usize index) noexcept {
    AssetRequest request;
    request.id = entries_[index].asset;
    request.expectedType = TypeIdOf<AbilityCue>();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    auto callback = AssetReadyCallback::TryCreate(
        *allocator_,
        [inbox = inbox_, index](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->library != nullptr) {
                inbox->library->OnLoaded(index, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto waiting = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        return waiting;
    }

    entries_[index].ticket = Move(ticket.Value());
    return Result<void>::Success();
}

void AbilityCueLibrary::OnLoaded(usize index, Result<AssetLease> lease) noexcept {
    Entry& entry = entries_[index];
    entry.ticket = LoadTicket{};
    const auto built = lease ? Build(entry, lease.Value()) : Result<void>::Failure(lease.Error());
    if (!built) {
        Log::Error(LogAbilities, "Ability cue {Asset} could not be loaded: {Error}", entry.asset,
                   ErrorCodeName(built.Error()));
    }

    if (--left_ == 0) {
        BuildTable();
    }
}

Result<void> AbilityCueLibrary::Build(Entry& entry, const AssetLease& lease) noexcept {
    ErrorCode error = ErrorCode::None;
    Array<AbilityCueIssue> issues(*allocator_);
    auto opened = manager_->With(lease, [&](ObjectHandle asset) noexcept {
        ObjectRegistry& assets = manager_->Registry();
        auto made = MakeAbilityCueTemplate(assets, assets.OwnerAccess(), asset, *dictionary_,
                                           *allocator_, issues);
        if (made) {
            entry.cue = Move(made.Value());
        } else {
            error = made.Error();
        }
    });
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    LogCueIssues(entry.asset, issues);
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

void AbilityCueLibrary::BuildTable() noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (!entry.cue) {
            continue;
        }

        auto slot = byTag_.FindOrAdd(entry.cue->tag.value, index);
        if (!slot) {
            Log::Error(LogAbilities, "Ability cue {Asset} could not be used: {Error}", entry.asset,
                       ErrorCodeName(slot.Error()));
            continue;
        }

        const usize owner = *slot.Value().value;
        if (owner != index) {
            Log::Error(LogAbilities,
                       "Ability cues {First} and {Second} answer to the same tag {Tag}. Only the "
                       "first is used",
                       entries_[owner].asset, entry.asset, dictionary_->Name(entry.cue->tag));
        }
    }

    const HashSet<uint32> wanted = Move(wanted_);
    wanted_.Clear();
    wanted.ForEach([&](uint32 tag) noexcept { PreloadTag(tags::TagId{tag}); });
}

// --- 찾기 ---

usize AbilityCueLibrary::FindNearest(tags::TagId tag) const noexcept {
    for (tags::TagId at = tag; at.IsValid(); at = dictionary_->Parent(at)) {
        if (const usize* const found = byTag_.Find(at.value)) {
            return *found;
        }
    }

    return IndexNone;
}

usize AbilityCueLibrary::Find(tags::TagId tag) const noexcept {
    ROCKS_ASSERT(IsReady());
    return FindNearest(tag);
}

usize AbilityCueLibrary::ParentOf(usize cue) const noexcept {
    const AbilityCueTemplate& data = *entries_[cue].cue;
    return data.callParent ? FindNearest(dictionary_->Parent(data.tag)) : IndexNone;
}

// --- 이펙트와 소리 ---

// 아직 읽지 않았으면 읽기 시작한다. 실패하면 읽지 않은 채다.
Result<void> AbilityCueLibrary::StartAssets(usize cue) noexcept {
    if (entries_[cue].assets != AssetsState::NotAsked) {
        return Result<void>::Success();
    }

    const auto asked = RequestAssets(cue);
    if (!asked) {
        return Result<void>::Failure(asked.Error());
    }

    entries_[cue].assets = asked.Value() ? AssetsState::Loading : AssetsState::Settled;
    loadingAssets_ += asked.Value() ? 1 : 0;
    return Result<void>::Success();
}

bool AbilityCueLibrary::PrepareAssets(usize cue) noexcept {
    Entry& entry = entries_[cue];
    if (const auto started = StartAssets(cue); !started) {
        Log::Error(LogAbilities, "The assets of ability cue {Asset} could not be loaded: {Error}",
                   entry.asset, ErrorCodeName(started.Error()));
        entry.assets = AssetsState::Settled;
    }

    return entry.assets == AssetsState::Settled;
}

void AbilityCueLibrary::Preload(Span<const tags::TagId> tags) noexcept {
    for (const tags::TagId tag : tags) {
        if (IsReady()) {
            PreloadTag(tag);
            continue;
        }

        if (auto kept = wanted_.Add(tag.value); !kept) {
            Log::Error(LogAbilities, "The assets of ability cues could not be read ahead: {Error}",
                       ErrorCodeName(kept.Error()));
            return;
        }
    }
}

void AbilityCueLibrary::PreloadTag(tags::TagId tag) noexcept {
    for (usize cue = FindNearest(tag); cue != IndexNone; cue = ParentOf(cue)) {
        // 다시 해 볼 때가 남았으므로 포기한 것으로 적지 않는다.
        if (const auto started = StartAssets(cue); !started) {
            Log::Error(LogAbilities,
                       "The assets of ability cue {Asset} could not be read ahead: {Error}",
                       entries_[cue].asset, ErrorCodeName(started.Error()));
        }
    }
}

Result<AssetLease> AbilityCueLibrary::LoadedAsset(usize cue, AssetId asset) const noexcept {
    for (const AssetLease& lease : entries_[cue].lease.Leases()) {
        bool isFound = lease.Asset() == asset;
        if (!isFound) {
            const auto source = manager_->SourceAssetOf(lease.Asset());
            isFound = source && source.Value() == asset;
        }

        if (isFound) {
            return manager_->DuplicateLease(lease);
        }
    }

    return Result<AssetLease>::Failure(ErrorCode::NotFound);
}

// 읽을 것이 없으면 거짓이다.
Result<bool> AbilityCueLibrary::RequestAssets(usize index) noexcept {
    const AssetId asset = entries_[index].asset;
    auto has = manager_->HasBundle(asset, CueAssetsBundle);
    if (!has || !has.Value()) {
        return has;
    }

    auto ticket = manager_->LoadPrimaryAsset(asset, Span<const StringView>(&CueAssetsBundle, 1));
    if (!ticket) {
        return Result<bool>::Failure(ticket.Error());
    }

    auto callback = PrimaryReadyCallback::TryCreate(
        *allocator_,
        [inbox = inbox_, index](Result<PrimaryAssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->library != nullptr) {
                inbox->library->OnAssetsLoaded(index, Move(lease));
            }
        });
    if (!callback) {
        return Result<bool>::Failure(callback.Error());
    }

    if (auto waiting = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        return Result<bool>::Failure(waiting.Error());
    }

    entries_[index].assetsTicket = Move(ticket.Value());
    return Result<bool>::Success(true);
}

void AbilityCueLibrary::OnAssetsLoaded(usize index, Result<PrimaryAssetLease> lease) noexcept {
    Entry& entry = entries_[index];
    entry.assetsTicket = PrimaryAssetTicket{};
    entry.assets = AssetsState::Settled;
    --loadingAssets_;
    if (lease) {
        entry.lease = Move(lease.Value());
    } else {
        Log::Error(LogAbilities, "The assets of ability cue {Asset} could not be loaded: {Error}",
                   entry.asset, ErrorCodeName(lease.Error()));
    }
}

} // namespace rocks::detail
