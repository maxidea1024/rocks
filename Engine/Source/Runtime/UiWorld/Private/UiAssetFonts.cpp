#include <UiWorld/UiAssetFonts.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Meta/GeneratedType.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiAssetFonts{"UiWorld.AssetFonts"};

} // namespace

UiAssetFonts::UiAssetFonts(Allocator& allocator, AssetManager& assets) noexcept
    : allocator_(allocator), assets_(assets), provider_(allocator, assets), records_(allocator) {
}

UiAssetFonts::~UiAssetFonts() noexcept {
    Shutdown();
}

Result<void> UiAssetFonts::Acquire(UiAssetKey key) noexcept {
    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (Record* const existing = records_.Find(key.id)) {
        ++existing->users;
        return Result<void>::Success();
    }

    if (auto inserted = records_.Insert(key.id, Record{}); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    Record& record = *records_.Find(key.id);
    record.users = 1;
    record.version = ++lastVersion_;
    // 메모리에 있는 글꼴은 첫 글자부터 그 글꼴로 보인다.
    auto resident = assets_.AcquireResidentLease(AssetId{key.id});
    Result<void> started = Result<void>::Success();
    if (resident) {
        record.asset = resident.Value().Asset();
        record.watch.Note(assets_, record.asset);
        started = Adopt(record, resident.Value());
    } else {
        started = StartLoad(key.id, record);
    }

    if (started) {
        return started;
    }

    if (started.Error() == ErrorCode::OutOfMemory) {
        (void)records_.Erase(key.id);
        return started;
    }

    (void)Fail(key.id, record, started.Error());
    return Result<void>::Success();
}

void UiAssetFonts::Release(UiAssetKey key) noexcept {
    Record* const record = records_.Find(key.id);
    if (record != nullptr && --record->users == 0) {
        (void)records_.Erase(key.id);
    }
}

UiFontState UiAssetFonts::Find(UiAssetKey key) const noexcept {
    const Record* const record = records_.Find(key.id);
    if (record == nullptr) {
        return {.status = UiAssetStatus::Failed};
    }

    UiFontState state{.status = record->status, .version = record->version};
    if (record->spec && !record->spec->UsesHostDefault()) {
        state.spec = &record->spec->Composite();
    }

    return state;
}

bool UiAssetFonts::NeedsLoad(const Guid& key, const Record& record) const noexcept {
    const auto asset = assets_.ResolveLocalizedAsset(AssetId{key});
    return (asset && !(asset.Value() == record.asset)) ||
           record.watch.NeedsRequest(assets_, record.asset, record.failed && !record.load);
}

Result<void> UiAssetFonts::StartLoad(const Guid& key, Record& record) noexcept {
    // 버린 읽기의 통지는 그 읽기의 Load에만 닿는다.
    record.ticket = LoadTicket();
    record.load.Reset();
    // 도중에 실패하면 비어 있는 채로 남는다.
    record.asset = AssetId{};
    record.failed = false;
    const auto asset = assets_.ResolveLocalizedAsset(AssetId{key});
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto load = SharedPtr<Load>::TryMake(allocator_);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [load = load.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            load->done = true;
            if (lease) {
                load->lease = Move(lease.Value());
            } else {
                load->error = lease.Error();
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    record.watch.Note(assets_, asset.Value());
    AssetRequest request;
    request.id = AssetId{key};
    request.expectedType = GeneratedType<Font>::Id();
    auto ticket = assets_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    if (auto listening = assets_.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !listening) {
        return listening;
    }

    record.asset = asset.Value();
    record.ticket = Move(ticket.Value());
    record.load = Move(load.Value());
    return Result<void>::Success();
}

Result<void> UiAssetFonts::Adopt(Record& record, AssetLease& lease) noexcept {
    auto spec = provider_.Resolve(lease);
    if (!spec) {
        return Result<void>::Failure(spec.Error());
    }

    record.spec = Move(spec.Value());
    record.lease = assets_.CanRefreshAssets() ? Move(lease) : AssetLease();
    record.status = UiAssetStatus::Ready;
    record.version = ++lastVersion_;
    record.failed = false;
    return Result<void>::Success();
}

bool UiAssetFonts::Fail(const Guid& key, Record& record, ErrorCode error) noexcept {
    record.ticket = LoadTicket();
    record.load.Reset();
    record.failed = true;
    // 요청하지 못한 것도 에셋이 바뀔 때만 다시 한다.
    if (record.asset.IsNull()) {
        if (const auto asset = assets_.ResolveLocalizedAsset(AssetId{key})) {
            record.asset = asset.Value();
        }
    }

    if (record.status == UiAssetStatus::Ready) {
        Log::Warning(LogUiAssetFonts,
                     "The new version of font asset {Asset} could not be loaded: {Error}; the "
                     "current version stays",
                     AssetId{key}, ErrorCodeName(error));
        return false;
    }

    Log::Warning(LogUiAssetFonts, "Font asset {Asset} could not be loaded: {Error}", AssetId{key},
                 ErrorCodeName(error));
    if (record.status == UiAssetStatus::Failed) {
        return false;
    }

    record.status = UiAssetStatus::Failed;
    record.version = ++lastVersion_;
    return true;
}

bool UiAssetFonts::UpdateRecord(const Guid& key, Record& record) noexcept {
    // 이미 지난 읽기는 끝났어도 쓰지 않는다.
    if (NeedsLoad(key, record)) {
        if (auto started = StartLoad(key, record); !started) {
            // 메모리가 모자랐으면 asset이 비어 있어 다음 Update가 다시 요청한다.
            return started.Error() != ErrorCode::OutOfMemory && Fail(key, record, started.Error());
        }
    }

    if (!record.load || !record.load->done) {
        return false;
    }

    if (record.load->error != ErrorCode::None) {
        return Fail(key, record, record.load->error);
    }

    if (auto adopted = Adopt(record, record.load->lease); !adopted) {
        // 메모리가 모자랐으면 읽은 것을 두고 다음 Update가 다시 푼다.
        return adopted.Error() != ErrorCode::OutOfMemory && Fail(key, record, adopted.Error());
    }

    record.ticket = LoadTicket();
    record.load.Reset();
    return true;
}

bool UiAssetFonts::Update() noexcept {
    if (shutDown_ || records_.Count() == 0) {
        return false;
    }

    bool changed = false;
    records_.ForEach(
        [&](const Guid& key, Record& record) noexcept { changed |= UpdateRecord(key, record); });
    if (changed) {
        ++revision_;
    }

    return IsLoading();
}

bool UiAssetFonts::IsLoading() const noexcept {
    if (shutDown_ || records_.Count() == 0) {
        return false;
    }

    // 바꾸기로 적힌 에셋이 있으면 곧 새 판이 나올 수 있다.
    bool loading = assets_.PendingRefreshes() != 0;
    records_.ForEach([&](const Guid& key, const Record& record) noexcept {
        loading = loading || static_cast<bool>(record.load) || NeedsLoad(key, record);
    });
    return loading;
}

void UiAssetFonts::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    records_.Clear();
    provider_.Shutdown();
    ++revision_;
}

} // namespace rocks::ui
