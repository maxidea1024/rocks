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
    : allocator_(&allocator), entries_(allocator), byTag_(allocator), wanted_(allocator),
      replaced_(allocator) {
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
        Read(index);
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
    replaced_.Clear();
    left_ = 0;
    loadingAssets_ = 0;
    manager_ = nullptr;
}

// --- 읽기 ---

void AbilityCueLibrary::Read(usize index) noexcept {
    Reading& reading = entries_[index].reading;
    reading = Reading{};
    reading.serial = ++lastSerial_;
    if (auto requested = Request(index); !requested) {
        OnLoaded(index, reading.serial, Result<AssetLease>::Failure(requested.Error()));
    }
}

Result<void> AbilityCueLibrary::Request(usize index) noexcept {
    Entry& entry = entries_[index];
    // 읽는 동안 다시 저장하면 다 읽은 뒤에 알아챈다.
    entry.watch.Note(*manager_, entry.asset);
    AssetRequest request;
    request.id = entry.asset;
    request.expectedType = TypeIdOf<AbilityCue>();
    auto ticket = manager_->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    auto callback = AssetReadyCallback::TryCreate(
        *allocator_, [inbox = inbox_, index, serial = entry.reading.serial](
                         Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->library != nullptr) {
                inbox->library->OnLoaded(index, serial, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto waiting = manager_->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        return waiting;
    }

    entry.reading.ticket = Move(ticket.Value());
    return Result<void>::Success();
}

void AbilityCueLibrary::OnLoaded(usize index, uint64 serial, Result<AssetLease> lease) noexcept {
    Entry& entry = entries_[index];
    // 그사이 또 저장해서 다시 읽는다.
    if (entry.reading.serial != serial) {
        return;
    }

    auto built = lease ? Build(entry.asset, lease.Value())
                       : Result<SharedPtr<const AbilityCueTemplate>>::Failure(lease.Error());
    if (!built) {
        Log::Error(LogAbilities, "Ability cue {Asset} could not be loaded: {Error}", entry.asset,
                   ErrorCodeName(built.Error()));
    }

    if (!built || !built.Value()) {
        EndReading(index, false);
        return;
    }

    entry.reading.cue = Move(built.Value());
    if (manager_->CanRefreshAssets()) {
        entry.reading.source = Move(lease.Value());
    }

    if (entry.assets != AssetsState::NotAsked) {
        // 새 사본이 옛 묶음에 없는 이펙트를 가리킬 수 있으므로 함께 바꾼다.
        const auto asked = RequestAssets(index, serial, entry.reading.assetsTicket);
        if (!asked) {
            Log::Error(LogAbilities,
                       "The assets of ability cue {Asset} could not be loaded: {Error}",
                       entry.asset, ErrorCodeName(asked.Error()));
            EndReading(index, false);
            return;
        }

        if (asked.Value()) {
            return;
        }
    }

    Adopt(index, PrimaryAssetLease(*allocator_), manager_->CompletedRefreshes());
}

// 에셋에 잘못이 있으면 로그에 모두 남기고 null이다.
Result<SharedPtr<const AbilityCueTemplate>>
AbilityCueLibrary::Build(AssetId asset, const AssetLease& lease) noexcept {
    using Built = Result<SharedPtr<const AbilityCueTemplate>>;
    ErrorCode error = ErrorCode::None;
    SharedPtr<const AbilityCueTemplate> cue;
    Array<AbilityCueIssue> issues(*allocator_);
    auto opened = manager_->With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& assets = manager_->Registry();
        auto made = MakeAbilityCueTemplate(assets, assets.OwnerAccess(), object, *dictionary_,
                                           *allocator_, issues);
        if (made) {
            cue = Move(made.Value());
        } else {
            error = made.Error();
        }
    });
    if (!opened) {
        return Built::Failure(opened.Error());
    }

    LogCueIssues(asset, issues);
    return error == ErrorCode::None ? Built::Success(Move(cue)) : Built::Failure(error);
}

// 다 읽은 판을 쓴다. assets는 그 판의 이펙트와 소리다.
void AbilityCueLibrary::Adopt(usize index, PrimaryAssetLease&& assets,
                              uint64 requestedAt) noexcept {
    Entry& entry = entries_[index];
    if (const auto replaced = Replace(entry); !replaced) {
        Log::Error(LogAbilities, "Ability cue {Asset} could not be loaded: {Error}", entry.asset,
                   ErrorCodeName(replaced.Error()));
        EndReading(index, false);
        return;
    }

    entry.source = Move(entry.reading.source);
    if (entry.assets != AssetsState::NotAsked) {
        // 옛 판의 것을 아직 읽고 있었으면 그만둔다.
        SettleAssets(entry);
    }

    KeepAssets(entry, Move(assets), requestedAt);
    EndReading(index, true);
}

void AbilityCueLibrary::KeepAssets(Entry& entry, PrimaryAssetLease&& lease,
                                   uint64 requestedAt) noexcept {
    entry.lease = Move(lease);
    entry.assetsRevision = RevisionOf(entry.lease);
    entry.assetsRequestedAt = requestedAt;
    // 판 번호는 저장이 끝나기 전에 먼저 오를 수 있다. 그러면 옛 판을 받고도 새 번호를 적는다.
    entry.isUnsure =
        !entry.lease.Leases().IsEmpty() &&
        (manager_->CompletedRefreshes() != requestedAt || manager_->PendingRefreshes() != 0);
}

// entry.cue를 읽은 사본으로 바꾼다. 실패하면 아무것도 바뀌지 않는다.
Result<void> AbilityCueLibrary::Replace(Entry& entry) noexcept {
    if (left_ > 0) {
        // 테이블은 처음 읽기가 모두 끝나면 만든다.
        entry.cue = Move(entry.reading.cue);
        return Result<void>::Success();
    }

    if (auto reserved = replaced_.TryEnsureCapacity(replaced_.Size() + 1); !reserved) {
        return reserved;
    }

    SharedPtr<const AbilityCueTemplate> previous = Move(entry.cue);
    entry.cue = Move(entry.reading.cue);
    if (!previous || previous->tag != entry.cue->tag) {
        HashMap<uint32, usize> table(*allocator_);
        if (auto filled = FillTable(table); !filled) {
            entry.cue = Move(previous);
            return filled;
        }

        byTag_ = Move(table);
    }

    if (previous) {
        (void)replaced_.TryPushBack(Move(previous));
    }

    ++replacements_;
    return Result<void>::Success();
}

void AbilityCueLibrary::EndReading(usize index, bool isUsed) noexcept {
    Entry& entry = entries_[index];
    entry.reading = Reading{};
    entry.isFailed = !isUsed;
    recheck_ = true;
    if (!isUsed && entry.cue) {
        Log::Error(LogAbilities,
                   "The new version of ability cue {Asset} cannot be used. The previous version "
                   "stays in use",
                   entry.asset);
    }

    if (left_ > 0 && --left_ == 0) {
        BuildTable();
    }
}

void AbilityCueLibrary::BuildTable() noexcept {
    if (const auto filled = FillTable(byTag_); !filled) {
        Log::Error(LogAbilities, "Some ability cues could not be listed by their tags: {Error}",
                   ErrorCodeName(filled.Error()));
    }

    const HashSet<uint32> wanted = Move(wanted_);
    wanted_.Clear();
    wanted.ForEach([&](uint32 tag) noexcept { PreloadTag(tags::TagId{tag}); });
}

// 넣지 못한 에셋이 있어도 나머지는 넣는다. 그때는 첫 오류다.
Result<void> AbilityCueLibrary::FillTable(HashMap<uint32, usize>& table) const noexcept {
    ErrorCode error = ErrorCode::None;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (!entry.cue) {
            continue;
        }

        const auto slot = table.FindOrAdd(entry.cue->tag.value, index);
        if (!slot) {
            error = error == ErrorCode::None ? slot.Error() : error;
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

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// --- 다시 저장한 에셋(3.7절) ---

void AbilityCueLibrary::Update() noexcept {
    if (!IsReady() || !manager_->CanRefreshAssets()) {
        return;
    }

    const uint64 completed = manager_->CompletedRefreshes();
    if (completed == seenRefreshes_ && !recheck_) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (IsOld(entries_[index])) {
            Read(index);
        }
    }
}

// 새로 읽어야 하는지다.
bool AbilityCueLibrary::IsOld(const Entry& entry) const noexcept {
    const bool isReading = entry.reading.serial != 0;
    if (entry.watch.NeedsRequest(*manager_, entry.asset, !isReading && entry.isFailed)) {
        return true;
    }

    // 읽는 중에 묶음의 에셋이 바뀐 것은 다 읽은 뒤에 본다. 쓰지 못한 판은 저장이 있어야 다시
    // 읽는다. 끝나지 않은 저장은 끝날 때까지 기다린다.
    if (isReading || entry.isFailed) {
        return false;
    }

    return (entry.isUnsure && manager_->CompletedRefreshes() != entry.assetsRequestedAt) ||
           RevisionOf(entry.lease) != entry.assetsRevision;
}

// 판 번호는 늘기만 하므로 하나라도 바뀌면 합이 달라진다.
uint64 AbilityCueLibrary::RevisionOf(const PrimaryAssetLease& assets) const noexcept {
    uint64 sum = 0;
    for (const AssetLease& lease : assets.Leases()) {
        sum += manager_->AssetRevision(lease.Asset());
    }

    return sum;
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

    Entry& entry = entries_[cue];
    if (entry.reading.serial == 0 && !entry.isFailed) {
        // 이 읽기가 실패하면 지금보다 나중에 끝난 저장이 있을 때만 다시 읽는다.
        entry.watch.completed = manager_->CompletedRefreshes();
    }

    const uint64 serial = ++lastSerial_;
    const auto asked = RequestAssets(cue, serial, entry.assetsTicket);
    if (!asked) {
        return Result<void>::Failure(asked.Error());
    }

    if (asked.Value()) {
        entry.assets = AssetsState::Loading;
        entry.assetsSerial = serial;
        ++loadingAssets_;
    } else {
        entry.assets = AssetsState::Settled;
    }

    return Result<void>::Success();
}

bool AbilityCueLibrary::PrepareAssets(usize cue) noexcept {
    Entry& entry = entries_[cue];
    if (const auto started = StartAssets(cue); !started) {
        Log::Error(LogAbilities, "The assets of ability cue {Asset} could not be loaded: {Error}",
                   entry.asset, ErrorCodeName(started.Error()));
        entry.assets = AssetsState::Settled;
        entry.isFailed = true;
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

// 읽을 것이 없으면 거짓이다. 답은 serial과 함께 OnAssetsLoaded로 온다.
Result<bool> AbilityCueLibrary::RequestAssets(usize index, uint64 serial,
                                              PrimaryAssetTicket& ticket) noexcept {
    const AssetId asset = entries_[index].asset;
    auto has = manager_->HasBundle(asset, CueAssetsBundle);
    if (!has || !has.Value()) {
        return has;
    }

    const uint64 requestedAt = manager_->CompletedRefreshes();
    auto requested = manager_->LoadPrimaryAsset(asset, Span<const StringView>(&CueAssetsBundle, 1));
    if (!requested) {
        return Result<bool>::Failure(requested.Error());
    }

    auto callback = PrimaryReadyCallback::TryCreate(
        *allocator_, [inbox = inbox_, index, serial, requestedAt](Result<PrimaryAssetLease> lease,
                                                                  const AssetDiagnostic&) noexcept {
            if (inbox->library != nullptr) {
                inbox->library->OnAssetsLoaded(index, serial, requestedAt, Move(lease));
            }
        });
    if (!callback) {
        return Result<bool>::Failure(callback.Error());
    }

    if (auto waiting = manager_->OnReady(requested.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        return Result<bool>::Failure(waiting.Error());
    }

    ticket = Move(requested.Value());
    return Result<bool>::Success(true);
}

void AbilityCueLibrary::OnAssetsLoaded(usize index, uint64 serial, uint64 requestedAt,
                                       Result<PrimaryAssetLease> lease) noexcept {
    Entry& entry = entries_[index];
    const bool isNewVersion = entry.reading.serial == serial;
    if (!isNewVersion && entry.assetsSerial != serial) {
        return;
    }

    if (!lease) {
        Log::Error(LogAbilities, "The assets of ability cue {Asset} could not be loaded: {Error}",
                   entry.asset, ErrorCodeName(lease.Error()));
    }

    if (isNewVersion) {
        if (lease) {
            Adopt(index, Move(lease.Value()), requestedAt);
        } else {
            EndReading(index, false);
        }

        return;
    }

    SettleAssets(entry);
    recheck_ = true;
    if (lease) {
        KeepAssets(entry, Move(lease.Value()), requestedAt);
    } else {
        entry.isFailed = true;
    }
}

// 처음 읽기를 끝내거나 그만둔다.
void AbilityCueLibrary::SettleAssets(Entry& entry) noexcept {
    loadingAssets_ -= entry.assets == AssetsState::Loading ? 1 : 0;
    entry.assets = AssetsState::Settled;
    entry.assetsSerial = 0;
    entry.assetsTicket = PrimaryAssetTicket{};
}

} // namespace rocks::detail
