#include <EditorFramework/Thumbnails/AssetThumbnailService.h>

#include "AssetThumbnailKey.h"
#include "AssetThumbnailStore.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RasterCodec/RasterDecode.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

namespace {

// 저장소에 한꺼번에 맡기는 읽기 수다. 빠르게 스크롤할 때 지나간 타일의 읽기가 줄을 막지 않게 한다.
constexpr uint32 MaxPendingReads = 8;
// 그림 한 픽셀의 byte 수다(RGBA8).
constexpr usize ThumbnailBytesPerPixel = 4;
// 이만큼 Tick이 지나도 다 만들지 못했으면 기다리는 다음 것에 차례를 준다(STD348). 60fps에서
// 10초쯤이다.
constexpr uint32 MaxPaintingTicks = 600;

// 일감이 맡긴 계산이다. 계산(모듈의 코드)을 먼저 부순 뒤 모듈의 lease를 놓는다.
struct LeasedWork {
    ModuleLease lease;
    Function<void(WorkerTaskContext&)> body;

    void operator()(WorkerTaskContext& context) noexcept {
        body(context);
    }
};

} // namespace

AssetThumbnailService::AssetThumbnailService(Allocator& allocator, Sources&& sources) noexcept
    : allocator_(allocator), sources_(Move(sources)), entries_(allocator), holders_(allocator),
      closure_(allocator), workers_(allocator), work_(allocator), abandoned_(allocator),
      indexRevision_(sources_.index.Revision()), derivedRevision_(sources_.index.DerivedRevision()),
      kindRevision_(sources_.kinds.Revision()),
      editRevision_(sources_.editRevision.IsBound() ? sources_.editRevision.Execute() : 0),
      extensionRevision_(sources_.extensions.AssetThumbnailRevision()) {
    if (sources_.packages != nullptr) {
        auto added = sources_.packages->AddOutsideReadStop(
            Delegate<void()>::CreateLambda([this]() noexcept { StopWork(); }));
        if (added) {
            readStop_ = added.Value();
        } else {
            Log::Error(
                LogEditorFramework,
                "The asset thumbnails cannot be told to stop reading before a move ({Error})",
                ErrorCodeName(added.Error()));
        }
    }
}

AssetThumbnailService::~AssetThumbnailService() noexcept {
    if (link_) {
        link_->service = nullptr;
    }

    if (sources_.packages != nullptr) {
        sources_.packages->RemoveOutsideReadStop(readStop_);
    }

    DropPainting();
    if (hasWorkers_) {
        // 버린 일감의 계산이 남아 있을 수 있다. 시작한 것은 취소를 보고 멈춘다.
        if (auto stopped = workers_.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
            Log::Error(LogEditorFramework,
                       "The asset thumbnail workers did not shut down cleanly ({Error})",
                       ErrorCodeName(stopped.Error()));
        }
    }

    DropStage();
    for (Entry& entry : entries_) {
        Hide(entry);
    }
}

Result<AssetThumbnailToken> AssetThumbnailService::Request(AssetId asset,
                                                           ChangeHandler&& onChanged) noexcept {
    if (asset == AssetId{}) {
        return Result<AssetThumbnailToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (!link_) {
        auto link = SharedPtr<AssetThumbnailToken::Link>::TryMake(allocator_);
        if (!link) {
            return Result<AssetThumbnailToken>::Failure(link.Error());
        }

        link_ = Move(link.Value());
        link_->service = this;
    }

    if (auto reserved = holders_.TryEnsureCapacity(holders_.Size() + 1); !reserved) {
        return Result<AssetThumbnailToken>::Failure(reserved.Error());
    }

    auto ensured = EnsureEntry(asset);
    if (!ensured) {
        return Result<AssetThumbnailToken>::Failure(ensured.Error());
    }

    Entry* entry = ensured.Value();
    if (!IsWanted(*entry)) {
        entry->order = nextOrder_++;
    }

    ++entry->holders;
    hasPendingWork_ = true;
    const uint64 handle = nextHandle_++;
    // 위에서 확보했으므로 실패하지 않는다.
    (void)holders_.TryPushBack(
        Holder{.handle = handle, .asset = asset, .onChanged = Move(onChanged)});
    return Result<AssetThumbnailToken>::Success(AssetThumbnailToken(link_, handle, asset));
}

Result<AssetThumbnailService::Entry*> AssetThumbnailService::EnsureEntry(AssetId asset) noexcept {
    if (Entry* entry = FindEntry(asset); entry != nullptr) {
        return Result<Entry*>::Success(entry);
    }

    if (auto added = entries_.TryPushBack(Entry{.asset = asset}); !added) {
        return Result<Entry*>::Failure(added.Error());
    }

    return Result<Entry*>::Success(&entries_[entries_.Size() - 1]);
}

Result<void> AssetThumbnailService::Refresh(AssetId asset) noexcept {
    if (asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ensured = EnsureEntry(asset);
    if (!ensured) {
        return Result<void>::Failure(ensured.Error());
    }

    // 만들던 것은 앞의 모습이다. 처음부터 다시 만든다.
    if (painting_ && painting_->asset == asset) {
        DropPainting();
    }

    Entry& entry = *ensured.Value();
    if (!IsWanted(entry)) {
        entry.order = nextOrder_++;
    }

    entry.isRefreshing = true;
    entry.isKeyStale = true;
    entry.hasFailed = false;
    if (entry.hasKey && entry.stage == Stage::Settled) {
        entry.stage = Stage::Unpainted;
    }

    hasPendingWork_ = true;
    return Result<void>::Success();
}

void AssetThumbnailService::Release(uint64 handle) noexcept {
    usize at = 0;
    while (at < holders_.Size() && holders_[at].handle != handle) {
        ++at;
    }

    Entry* entry = at < holders_.Size() ? FindEntry(holders_[at].asset) : nullptr;
    if (entry == nullptr) {
        return;
    }

    (void)holders_.TryRemoveAt(at);

    --entry->holders;
    if (entry->holders == 0) {
        entry->released = nextOrder_++;
    }
}

AssetThumbnailService::Entry* AssetThumbnailService::FindEntry(AssetId asset) noexcept {
    for (Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

const AssetThumbnailService::Entry* AssetThumbnailService::FindEntry(AssetId asset) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

AssetThumbnailView AssetThumbnailService::Find(AssetId asset) const noexcept {
    const Entry* entry = FindEntry(asset);
    if (entry == nullptr) {
        return {};
    }

    if (entry->texture != ui::NoUiTexture) {
        return {.state = AssetThumbnailState::Ready,
                .texture = entry->texture,
                .width = entry->width,
                .height = entry->height};
    }

    const bool isPending = entry->isKeyStale || entry->stage != Stage::Settled;
    return {.state = isPending ? AssetThumbnailState::Pending : AssetThumbnailState::Unavailable};
}

const AssetThumbnailExtension* AssetThumbnailService::FindExtension(AssetId asset,
                                                                    TypeId& type) const noexcept {
    const auto found = sources_.index.FindById(asset);
    if (!found) {
        return nullptr;
    }

    type = found.Value()->type;
    if (const AssetThumbnailExtension* exact = sources_.extensions.FindAssetThumbnail(type)) {
        return exact;
    }

    const AssetKindDesc* kind = sources_.kinds.Find(type);
    return kind != nullptr ? sources_.extensions.FindAssetThumbnail(kind->type) : nullptr;
}

void AssetThumbnailService::NoteDerivedChanges() noexcept {
    const uint64 derived = sources_.index.DerivedRevision();
    if (derived == derivedRevision_) {
        return;
    }

    // 지형을 고치는 동안 자주 바뀐다. 파일이 있는 에셋의 키는 다시 셈하지 않는다.
    derivedRevision_ = derived;
    for (Entry& entry : entries_) {
        const auto found = sources_.index.FindById(entry.asset);
        const bool isDerived = found && found.Value()->derived;
        entry.isKeyStale = entry.isKeyStale || isDerived != entry.isDerived;
    }
}

void AssetThumbnailService::NoteChanges() noexcept {
    NoteDerivedChanges();
    const uint64 index = sources_.index.Revision();
    const uint64 kinds = sources_.kinds.Revision();
    const uint64 extensions = sources_.extensions.AssetThumbnailRevision();
    const uint64 edits = sources_.editRevision.IsBound() ? sources_.editRevision.Execute() : 0;
    if (index == indexRevision_ && kinds == kindRevision_ && extensions == extensionRevision_ &&
        edits == editRevision_) {
        return;
    }

    // 등록이 빠졌으면 그 모듈의 일감을 바로 놓는다. 그림은 등록이 돌아오면 다시 만든다.
    const bool hasExtensionChange = extensions != extensionRevision_;
    if (hasExtensionChange) {
        DropPainting();
        DropStage();
    }

    indexRevision_ = index;
    kindRevision_ = kinds;
    editRevision_ = edits;
    extensionRevision_ = extensions;
    for (Entry& entry : entries_) {
        entry.isKeyStale = true;
        if (hasExtensionChange && entry.hasFailed) {
            // 무대·그리는 법이 새로 왔으면 못 만들던 까닭이 사라졌을 수 있다(STD346).
            entry.hasFailed = false;
            entry.hasKey = false;
        }
    }
}

Result<ContentHash>
AssetThumbnailService::MakeKey(Entry& entry, const AssetThumbnailExtension& extension) noexcept {
    entry.isSnapshot = extension.isSnapshot;
    if (extension.isSnapshot) {
        entry.subject = AssetId{};
        return MakeAssetThumbnailKey(sources_.index, entry.asset, extension.version, closure_,
                                     {.isSnapshot = true});
    }

    AssetId subject{};
    if (extension.findSubject.IsBound()) {
        auto found = extension.findSubject.Execute(sources_.index, entry.asset);
        if (!found) {
            return Result<ContentHash>::Failure(found.Error());
        }

        if (found.Value().IsNull()) {
            return Result<ContentHash>::Failure(ErrorCode::NotFound);
        }

        subject = found.Value();
    }

    auto key = MakeAssetThumbnailKey(sources_.index, entry.asset, extension.version, closure_,
                                     {.subject = subject,
                                      .followsSoft = extension.followsSoftDependencies,
                                      .showsName = extension.showsName,
                                      .packages = sources_.packages});
    if (key) {
        // 실패하면 앞의 키가 그대로이므로 그 키의 대상도 그대로 둔다.
        entry.subject = subject;
    }

    return key;
}

void AssetThumbnailService::UpdateKey(Entry& entry) noexcept {
    const auto found = sources_.index.FindById(entry.asset);
    entry.isDerived = found && found.Value()->derived;
    TypeId type{};
    const AssetThumbnailExtension* extension = FindExtension(entry.asset, type);
    ErrorCode error = ErrorCode::NotFound;
    if (extension != nullptr) {
        auto key = MakeKey(entry, *extension);
        if (key) {
            entry.isKeyStale = false;
            entry.isUnsaved = MixEdits(key.Value());
            if (entry.hasKey && entry.key == key.Value()) {
                if (entry.stage == Stage::Settled && entry.hasFailed && !HasFailedKey(entry)) {
                    entry.hasFailed = false;
                    entry.stage = Stage::Unpainted;
                }

                return;
            }

            entry.key = key.Value();
            entry.hasKey = true;
            // 읽는 중이던 앞 키의 결과는 AdvanceReads가 버리고 새 키로 다시 읽는다.
            if (entry.stage != Stage::Reading) {
                entry.stage = HasFailedKey(entry) ? Stage::Settled : Stage::Wanted;
            }

            return;
        }

        error = key.Error();
    }

    // 색인에 없거나 같은 id가 둘이거나 그리는 법이 없는 에셋이다. 그 밖의 오류(할당 실패)는 다음
    // Tick이 다시 셈한다.
    if (error != ErrorCode::NotFound && error != ErrorCode::AlreadyExists) {
        return;
    }

    entry.isKeyStale = false;
    entry.hasKey = false;
    entry.isRefreshing = false;
    if (entry.stage != Stage::Reading) {
        entry.stage = Stage::Settled;
    }

    Hide(entry);
    // 그림이 없던 항목도 Pending에서 Unavailable로 바뀐다.
    entry.hasChanged = true;
}

void AssetThumbnailService::NoteMissing(Entry& entry) noexcept {
    if (entry.isSnapshot && !entry.isRefreshing) {
        // 찍어 둔 것이 없다. 다음 Refresh가 만든다.
        entry.stage = Stage::Settled;
        entry.hasChanged = true;
        return;
    }

    entry.stage = HasFailedKey(entry) ? Stage::Settled : Stage::Unpainted;
}

bool AssetThumbnailService::HasFailedKey(const Entry& entry) const noexcept {
    return entry.hasFailed && entry.failedKey == entry.key &&
           !(entry.isFailureRetriable && entry.failedRevision != indexRevision_);
}

void AssetThumbnailService::AdvanceReads() noexcept {
    for (Entry& entry : entries_) {
        if (entry.stage != Stage::Reading) {
            continue;
        }

        raster::RasterImage image(allocator_);
        const AssetThumbnailRead read = sources_.store.PollRead(entry.readKey, image);
        if (read == AssetThumbnailRead::Pending) {
            continue;
        }

        if (!entry.hasKey) {
            entry.stage = Stage::Settled;
            continue;
        }

        if (!(entry.key == entry.readKey)) {
            entry.stage = HasFailedKey(entry) ? Stage::Settled : Stage::Wanted;
            continue;
        }

        if (read == AssetThumbnailRead::Missing) {
            NoteMissing(entry);
            continue;
        }

        // 새로 만드는 동안에도 앞의 그림을 보인다.
        entry.stage = entry.isRefreshing ? Stage::Unpainted : Stage::Settled;
        auto shown = Show(entry, image);
        if (!shown && !entry.isRefreshing) {
            Fail(entry, entry.key, shown.Error());
        }
    }
}

void AssetThumbnailService::StartReads() noexcept {
    uint32 pending = 0;
    for (Entry& entry : entries_) {
        // 저장하지 않은 변경의 그림은 파일에 없다. 보일 그림이 있으면 새로 찍기 전에 읽지 않는다.
        const bool hasImage = entry.texture != ui::NoUiTexture;
        if (entry.stage == Stage::Wanted && (entry.isUnsaved || (entry.isRefreshing && hasImage))) {
            entry.stage = Stage::Unpainted;
        }

        pending += entry.stage == Stage::Reading ? 1 : 0;
    }

    while (pending < MaxPendingReads) {
        Entry* next = nullptr;
        for (Entry& entry : entries_) {
            const bool isCandidate = entry.stage == Stage::Wanted && IsWanted(entry);
            if (isCandidate && (next == nullptr || entry.order < next->order)) {
                next = &entry;
            }
        }

        if (next == nullptr) {
            return;
        }

        // 저장소에 맡기지 못하면(정지·할당 실패) 파일이 없는 것과 같다. 새로 만든다.
        if (!sources_.store.BeginRead(next->key)) {
            NoteMissing(*next);
            continue;
        }

        next->stage = Stage::Reading;
        next->readKey = next->key;
        ++pending;
    }
}

bool AssetThumbnailService::MixEdits(ContentHash& key) const noexcept {
    if (!sources_.editVersion.IsBound()) {
        return false;
    }

    bool hasEdit = false;
    for (const AssetId& reached : closure_) {
        const uint64 version = sources_.editVersion.Execute(reached);
        if (version != 0) {
            key = MixAssetThumbnailEdit(key, reached, version);
            hasEdit = true;
        }
    }

    return hasEdit;
}

void AssetThumbnailService::AdvancePainting() noexcept {
    if (!painting_) {
        return;
    }

    Painting& painting = *painting_;
    Entry* entry = FindEntry(painting.asset);
    const bool isCurrent = entry != nullptr && entry->hasKey && !entry->isKeyStale &&
                           entry->key == painting.key && entry->stage == Stage::Unpainted;
    // 읽기를 건 그림은 결과를 거둔 뒤에 버린다(렌더러에 남은 읽기를 두지 않는다).
    // 화면에서 사라진 에셋의 것은 끝까지 만든다(파일에 남아 다시 보일 때 쓴다).
    if (!isCurrent && !painting.isCapturing) {
        DropPainting();
        return;
    }

    raster::RasterImage image(allocator_);
    auto done = StepPainting(painting, image);
    if (done && !done.Value()) {
        YieldPainting(entry);
        return;
    }

    const ContentHash key = painting.key;
    const bool isUnsaved = painting.isUnsaved;
    const bool isRetriable = painting.usesWork;
    const uint64 startRevision = painting.indexRevision;
    DropPainting();
    if (!isCurrent) {
        return;
    }

    if (!done) {
        Fail(*entry, key, done.Error());
        // 워커가 읽던 파일이 그 사이 옮겨졌으면 키는 그대로다(키는 경로를 보지 않는다).
        entry->isFailureRetriable = isRetriable;
        entry->failedRevision = startRevision;
        entry->isKeyStale = isRetriable && startRevision != indexRevision_;
        return;
    }

    if (auto shown = Show(*entry, image); !shown) {
        Fail(*entry, key, shown.Error());
        return;
    }

    entry->isRefreshing = false;
    entry->stage = Stage::Settled;
    ++painted_;
    if (entry->isUnsaved || isUnsaved) {
        return;
    }

    const auto written = sources_.store.Write(key, Move(image));
    const ErrorCode error = written ? ErrorCode::None : written.Error();
    if (error != ErrorCode::None && error != reportedWrite_) {
        Log::Warning(LogEditorFramework,
                     "Asset thumbnails could not be handed to the thumbnail folder ({Error}); they "
                     "are made again the next time the editor starts",
                     ErrorCodeName(error));
    }

    reportedWrite_ = error;
}

void AssetThumbnailService::YieldPainting(Entry* entry) noexcept {
    // 맡긴 계산은 끝이 있고, 버리면 처음부터 다시 한다. 앞의 일감이 버리고 간 계산도 기다린다.
    if (painting_->usesWork && HasUnfinishedWork()) {
        return;
    }

    ++painting_->ticks;
    // 읽기를 걸었으면 곧 끝난다. 기다리는 것이 없으면 계속 만든다.
    if (entry == nullptr || painting_->ticks < MaxPaintingTicks || painting_->isCapturing ||
        !HasOtherUnpainted(entry->asset)) {
        return;
    }

    if (!entry->hasYielded) {
        Log::Info(LogEditorFramework,
                  "The thumbnail of asset {Asset} is still waiting for its {Stage}; other "
                  "thumbnails are made first",
                  entry->asset, painting_->isDrawing ? "content and shaders" : "asset to load");
    }

    entry->hasYielded = true;
    entry->order = nextOrder_++;
    DropPainting();
}

bool AssetThumbnailService::HasOtherUnpainted(AssetId asset) const noexcept {
    for (const Entry& entry : entries_) {
        if (!(entry.asset == asset) && IsWanted(entry) && entry.stage == Stage::Unpainted) {
            return true;
        }
    }

    return false;
}

Result<bool> AssetThumbnailService::StepPainting(Painting& painting,
                                                 raster::RasterImage& image) noexcept {
    if (painting.target == ui::NoUiTexture) {
        IntVec2 size;
        auto prepared = painting.job->Prepare(size);
        if (!prepared || !prepared.Value()) {
            return prepared;
        }

        const int32 maxSize = static_cast<int32>(AssetThumbnailMaxSize);
        if (size.x < 1 || size.y < 1 || size.x > maxSize || size.y > maxSize) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (AssetThumbnailPixelJob* pixels = painting.job->AsPixelJob(); pixels != nullptr) {
            return PaintPixels(*pixels, size, image);
        }

        painting.width = static_cast<uint32>(size.x);
        painting.height = static_cast<uint32>(size.y);
        auto target = sources_.makeTarget.Execute(painting.width, painting.height);
        if (!target) {
            return Result<bool>::Failure(target.Error());
        }

        painting.target = target.Value();
    }

    if (!painting.isDrawing) {
        if (auto drawn = painting.job->Draw(painting.target); !drawn) {
            return Result<bool>::Failure(drawn.Error());
        }

        painting.isDrawing = true;
    }

    if (!painting.isCapturing) {
        auto drawn = painting.job->IsDrawn();
        if (!drawn || !drawn.Value()) {
            return drawn;
        }

        auto capture = sources_.renderer.RequestCapture(painting.target);
        if (!capture) {
            return Result<bool>::Failure(capture.Error());
        }

        painting.capture = capture.Value();
        painting.isCapturing = true;
    }

    auto taken = sources_.renderer.TakeCapture(painting.capture, image.pixels);
    if (!taken && taken.Error() == ErrorCode::NotReady) {
        // 아직 GPU가 그리는 중이다. 다음 Tick에 다시 본다.
        return Result<bool>::Success(false);
    }

    painting.isCapturing = false;
    if (!taken) {
        return Result<bool>::Failure(taken.Error());
    }

    if (image.pixels.Size() !=
        static_cast<usize>(painting.width) * painting.height * ThumbnailBytesPerPixel) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    image.format = raster::PixelFormat::RGBA8;
    image.width = painting.width;
    image.height = painting.height;
    return Result<bool>::Success(true);
}

Result<bool> AssetThumbnailService::PaintPixels(AssetThumbnailPixelJob& job, IntVec2 size,
                                                raster::RasterImage& image) noexcept {
    const usize bytes =
        static_cast<usize>(size.x) * static_cast<usize>(size.y) * ThumbnailBytesPerPixel;
    image.format = raster::PixelFormat::RGBA8;
    image.width = static_cast<uint32>(size.x);
    image.height = static_cast<uint32>(size.y);
    image.pixels.Clear();
    if (auto sized = image.pixels.TryResize(bytes); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    if (auto painted = job.Paint(image); !painted) {
        return Result<bool>::Failure(painted.Error());
    }

    return Result<bool>::Success(true);
}

AssetThumbnailService::Entry* AssetThumbnailService::NextUnpainted() noexcept {
    Entry* next = nullptr;
    for (Entry& entry : entries_) {
        const bool isCandidate = entry.stage == Stage::Unpainted && IsWanted(entry);
        if (isCandidate && (next == nullptr || entry.order < next->order)) {
            next = &entry;
        }
    }

    return next;
}

bool AssetThumbnailService::ShowsUnsaved(const Entry& entry,
                                         const AssetThumbnailExtension& extension) noexcept {
    if (extension.isSnapshot || sources_.packages == nullptr) {
        return false;
    }

    const auto key = MakeAssetThumbnailKey(sources_.index, entry.asset, extension.version, closure_,
                                           {.subject = entry.subject,
                                            .followsSoft = extension.followsSoftDependencies,
                                            .packages = sources_.packages});
    if (!key) {
        // 닿는 에셋을 모르면 저장된 모습이라고 볼 수 없다.
        return true;
    }

    for (const AssetId& reached : closure_) {
        const EditorPackageInfo* const package = sources_.packages->Find(reached);
        if (package != nullptr && package->dirty) {
            return true;
        }
    }

    return false;
}

void AssetThumbnailService::StartPainting() noexcept {
    if (painting_) {
        return;
    }

    Entry* entry = NextUnpainted();
    if (entry == nullptr || (sources_.canPaint.IsBound() && !sources_.canPaint.Execute())) {
        return;
    }

    if (auto begun = BeginPainting(*entry); !begun) {
        Fail(*entry, entry->key, begun.Error());
    }
}

Result<void> AssetThumbnailService::BeginPainting(const Entry& entry) noexcept {
    TypeId type{};
    const AssetThumbnailExtension* extension = FindExtension(entry.asset, type);
    if (extension == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto painting = UniquePtr<Painting>::TryMake(allocator_);
    if (!painting) {
        return Result<void>::Failure(painting.Error());
    }

    painting.Value()->asset = entry.asset;
    painting.Value()->key = entry.key;
    painting.Value()->lease = extension->lease;
    painting.Value()->indexRevision = indexRevision_;
    painting.Value()->isUnsaved = ShowsUnsaved(entry, *extension);
    auto job = extension->make.Execute(AssetThumbnailArgs{
        .allocator = allocator_,
        .asset = entry.asset,
        .type = type,
        .subject = entry.subject,
        .preview = sources_.preview,
        .assets = sources_.assets.IsBound() ? sources_.assets.Execute() : nullptr,
        .packages = sources_.packages,
        .work = AssetThumbnailWork::CreateLambda(
            [this, lease = &extension->lease, using_ = &painting.Value()->usesWork](
                Function<void(WorkerTaskContext&)>&& body) noexcept {
                *using_ = true;
                return SubmitWork(*lease, Move(body));
            }),
        .stage = AssetThumbnailStageLender::CreateLambda(
            [this, using_ = &painting.Value()->usesStage]() noexcept {
                *using_ = true;
                return LendStage();
            }),
        .maxSize = static_cast<int32>(AssetThumbnailMaxSize)});
    if (!job) {
        return Result<void>::Failure(job.Error());
    }

    if (!job.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    painting.Value()->job = Move(job.Value());
    painting_ = Move(painting.Value());
    return Result<void>::Success();
}

Result<WorkerTaskHandle>
AssetThumbnailService::SubmitWork(const ModuleLease& lease,
                                  Function<void(WorkerTaskContext&)>&& body) noexcept {
    using Submitted = Result<WorkerTaskHandle>;
    if (!hasWorkers_) {
        // 그림은 한 번에 하나씩 만들므로 워커도 하나다.
        if (auto started = workers_.Start(WorkerSchedulerConfig{.workerCount = 1}); !started) {
            return Submitted::Failure(started.Error());
        }

        hasWorkers_ = true;
    }

    (void)HasUnfinishedWork();
    if (auto reserved = work_.TryEnsureCapacity(work_.Size() + 1); !reserved) {
        return Submitted::Failure(reserved.Error());
    }

    auto leased = Function<void(WorkerTaskContext&)>::TryCreate(
        allocator_, LeasedWork{.lease = lease, .body = Move(body)});
    if (!leased) {
        return Submitted::Failure(leased.Error());
    }

    auto submitted = workers_.Submit(Move(leased.Value()));
    if (!submitted) {
        return submitted;
    }

    auto kept = submitted.Value().Clone();
    if (!kept) {
        (void)submitted.Value().RequestCancel();
        return Submitted::Failure(kept.Error());
    }

    // 위에서 확보했으므로 실패하지 않는다.
    (void)work_.TryPushBack(Move(kept.Value()));
    return submitted;
}

bool AssetThumbnailService::HasUnfinishedWork() noexcept {
    for (usize at = work_.Size(); at > 0; --at) {
        const auto status = work_[at - 1].Status();
        const bool isUnfinished = status && (status.Value().state == WorkerTaskState::Pending ||
                                             status.Value().state == WorkerTaskState::Running ||
                                             status.Value().state == WorkerTaskState::Completing);
        if (!isUnfinished) {
            (void)work_.TryRemoveAt(at - 1);
        }
    }

    return !work_.IsEmpty();
}

void AssetThumbnailService::StopWork() noexcept {
    if (!HasUnfinishedWork()) {
        return;
    }

    if (painting_ && painting_->usesWork) {
        DropPainting();
    }

    for (const WorkerTaskHandle& task : work_) {
        (void)task.RequestCancel();
    }

    for (const WorkerTaskHandle& task : work_) {
        if (auto waited = task.Wait(); !waited) {
            Log::Error(LogEditorFramework, "A thumbnail read could not be stopped ({Error})",
                       ErrorCodeName(waited.Error()));
        }
    }

    work_.Clear();
}

void AssetThumbnailService::DropPainting() noexcept {
    if (!painting_) {
        return;
    }

    if (painting_->isCapturing) {
        // 결과를 가져가지 않으면 렌더러에 남는다. 기억하지 못하면(할당 실패) 편집기를 닫을
        // 때까지다.
        (void)abandoned_.TryPushBack(painting_->capture);
    }

    // 일감이 렌더 타깃에 건 그리기를 먼저 거둔 뒤 타깃을 놓는다.
    painting_->job.Reset();
    if (painting_->target != ui::NoUiTexture) {
        sources_.releaseTarget.Execute(painting_->target);
    }

    painting_.Reset();
}

void AssetThumbnailService::CollectAbandoned() noexcept {
    for (usize at = abandoned_.Size(); at > 0; --at) {
        Array<uint8> pixels(allocator_);
        const auto taken = sources_.renderer.TakeCapture(abandoned_[at - 1], pixels);
        if (taken || taken.Error() != ErrorCode::NotReady) {
            (void)abandoned_.TryRemoveAt(at - 1);
        }
    }
}

Result<AssetThumbnailStage*> AssetThumbnailService::LendStage() noexcept {
    using Lent = Result<AssetThumbnailStage*>;
    if (!stage_) {
        const AssetThumbnailStageExtension* extension =
            sources_.extensions.FindAssetThumbnailStage();
        if (extension == nullptr) {
            return Lent::Failure(ErrorCode::NotReady);
        }

        auto made = extension->make.Execute(allocator_, sources_.preview);
        if (!made) {
            return Lent::Failure(made.Error());
        }

        if (!made.Value()) {
            return Lent::Failure(ErrorCode::InvalidArgument);
        }

        stageLease_ = extension->lease;
        stage_ = Move(made.Value());
    }

    stageUsed_ = now_;
    return Lent::Success(stage_.Get());
}

void AssetThumbnailService::DropIdleStage() noexcept {
    if (painting_ && painting_->usesStage) {
        stageUsed_ = now_;
    }

    if (stage_ && now_ - stageUsed_ >= AssetThumbnailStageIdleSeconds) {
        DropStage();
    }
}

void AssetThumbnailService::DropStage() noexcept {
    stage_.Reset();
    stageLease_ = {};
}

void AssetThumbnailService::Fail(Entry& entry, const ContentHash& key, ErrorCode error) noexcept {
    if (entry.isRefreshing) {
        if (error == ErrorCode::Unsupported) {
            // 찍을 화면이 없다(그 사이 닫혔다).
            Log::Info(LogEditorFramework,
                      "The thumbnail of asset {Asset} was not taken because the asset is not open; "
                      "an earlier picture is kept",
                      entry.asset);
        } else {
            Log::Warning(LogEditorFramework,
                         "The thumbnail of asset {Asset} could not be taken ({Error}); an earlier "
                         "picture is kept",
                         entry.asset, ErrorCodeName(error));
        }

        entry.isRefreshing = false;
        // 앞의 그림은 파일에 남아 있을 수 있다.
        entry.stage = entry.texture != ui::NoUiTexture ? Stage::Settled : Stage::Wanted;
        return;
    }

    if (error == ErrorCode::Unsupported) {
        Log::Info(LogEditorFramework, "Asset {Asset} has no thumbnail; its type icon is shown",
                  entry.asset);
    } else {
        Log::Warning(LogEditorFramework,
                     "The thumbnail of asset {Asset} could not be made ({Error}); its type icon "
                     "is shown until the asset changes",
                     entry.asset, ErrorCodeName(error));
        ++failureCount_;
    }

    entry.hasFailed = true;
    entry.failedKey = key;
    entry.stage = Stage::Settled;
    Hide(entry);
    entry.hasChanged = true;
}

Result<void> AssetThumbnailService::Show(Entry& entry, const raster::RasterImage& image) noexcept {
    auto texture = sources_.renderer.CreateTexture(
        ui::UiTextureDesc{
            .width = image.width, .height = image.height, .format = ui::UiTextureFormat::Rgba8Srgb},
        image.pixels.View());
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    Hide(entry);
    entry.texture = texture.Value();
    entry.width = image.width;
    entry.height = image.height;
    entry.hasFailed = false;
    entry.hasYielded = false;
    entry.hasChanged = true;
    return Result<void>::Success();
}

void AssetThumbnailService::Hide(Entry& entry) noexcept {
    if (entry.texture == ui::NoUiTexture) {
        return;
    }

    sources_.renderer.ReleaseTexture(entry.texture);
    entry.texture = ui::NoUiTexture;
    entry.width = 0;
    entry.height = 0;
    entry.hasChanged = true;
}

void AssetThumbnailService::Trim() noexcept {
    usize shown = 0;
    for (const Entry& entry : entries_) {
        shown += entry.texture != ui::NoUiTexture ? 1 : 0;
    }

    while (shown > AssetThumbnailCacheCount) {
        Entry* oldest = nullptr;
        for (Entry& entry : entries_) {
            const bool isUnused = entry.holders == 0 && entry.texture != ui::NoUiTexture;
            if (isUnused && (oldest == nullptr || entry.released < oldest->released)) {
                oldest = &entry;
            }
        }

        if (oldest == nullptr) {
            break;
        }

        Hide(*oldest);
        --shown;
    }

    // 그림도 쥔 쪽도 없는 항목을 뺀다. 읽는 중이면 결과를 거둔 뒤에, 만들지 못한 것은 다시 해 보지
    // 않도록 남긴다.
    for (usize at = entries_.Size(); at > 0; --at) {
        const Entry& entry = entries_[at - 1];
        const bool isUnused = !IsWanted(entry) && entry.texture == ui::NoUiTexture;
        const bool isPainting = painting_ && painting_->asset == entry.asset;
        if (isUnused && !isPainting && !entry.hasFailed && entry.stage != Stage::Reading) {
            (void)entries_.TryRemoveAt(at - 1);
        }
    }
}

void AssetThumbnailService::Tick(double now) noexcept {
    now_ = now;
    sources_.store.Tick();
    CollectAbandoned();
    NoteChanges();
    for (Entry& entry : entries_) {
        // 만드는 중인 것은 쥔 쪽이 없어도 셈한다. 상관없는 에셋이 바뀌었다고 버리지 않는다.
        const bool isPainting = painting_ && painting_->asset == entry.asset;
        if (entry.isKeyStale && (IsWanted(entry) || isPainting)) {
            UpdateKey(entry);
        }
    }

    AdvanceReads();
    StartReads();
    AdvancePainting();
    StartPainting();
    DropIdleStage();
    Trim();
    NotePendingWork();
    NotifyChanged();
}

void AssetThumbnailService::NotifyChanged() noexcept {
    for (Entry& entry : entries_) {
        if (!entry.hasChanged) {
            continue;
        }

        entry.hasChanged = false;
        for (const Holder& holder : holders_) {
            if (holder.asset == entry.asset) {
                holder.onChanged.ExecuteIfBound();
            }
        }
    }
}

void AssetThumbnailService::NotePendingWork() noexcept {
    hasPendingWork_ = static_cast<bool>(painting_);
    for (const Entry& entry : entries_) {
        const bool isReading = entry.stage == Stage::Reading;
        const bool isWaiting =
            IsWanted(entry) && (entry.stage == Stage::Wanted || entry.isKeyStale);
        hasPendingWork_ = hasPendingWork_ || isReading || isWaiting;
    }

    if (hasPendingWork_ || NextUnpainted() == nullptr) {
        return;
    }

    // 막힌 만들기는 세지 않는다. 풀리면 다음 Tick이 시작한다.
    hasPendingWork_ = !sources_.canPaint.IsBound() || sources_.canPaint.Execute();
}

} // namespace rocks::editor
