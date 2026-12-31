#include "BakePreviewReceiver.h"

#include "../IgnisAllocator.h"
#include "../Lightmap/ReadVolumeFile.h"
#include "BakePreviewLayout.h"
#include "MakePreviewVolume.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Lightmap/LightmapLayersOf.h>
#include <IgnisCore/Preview/BakePreviewFile.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>

namespace rocks::bake_preview {

namespace BakePreviewReceiver_cpp {

namespace {

constexpr LogCategory LogIgnisPreview{"Ignis"};

} // namespace

} // namespace BakePreviewReceiver_cpp

BakePreviewBatch::BakePreviewBatch() noexcept
    : tiles(detail::IgnisAllocator()), units(detail::IgnisAllocator()) {
}

BakePreviewReceiver::BakePreviewReceiver() noexcept
    : directory_(detail::IgnisAllocator()), slots_(detail::IgnisAllocator()) {
}

Result<void> BakePreviewReceiver::Open(const BakeScene& scene, const ContentHash& sceneRevision,
                                       const BakePreviewLayout& layout, StringView outDirectory,
                                       const CancelToken& cancel) noexcept {
    auto directory =
        TryFormat(detail::IgnisAllocator(), "{}/{}", outDirectory, ignis::BakePreviewFolderName);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    if (auto sized = slots_.TryResize(layout.units.Size()); !sized) {
        return sized;
    }

    for (uint32& slot : slots_) {
        slot = ignis::BakeNoIndex;
    }

    scene_ = &scene;
    layout_ = &layout;
    sceneRevision_ = sceneRevision;
    directory_ = Move(directory.Value());
    cancel_ = cancel;
    return Result<void>::Success();
}

void BakePreviewReceiver::HandleEvent(void* context, StringView name, StringView data) noexcept {
    if (name != ignis::BakePreviewEventName) {
        return;
    }

    if (auto event = ignis::ParseBakePreviewEvent(data)) {
        static_cast<BakePreviewReceiver*>(context)->Handle(event.Value());
    }
}

void BakePreviewReceiver::Handle(const ignis::BakePreviewEvent& event) noexcept {
    using ignis::BakePreviewEventKind;
    if (event.kind == BakePreviewEventKind::Stopped) {
        Stop(ErrorCode::None);
        return;
    }

    if (event.kind == BakePreviewEventKind::Initial) {
        platform::LockGuard lock(mutex_);
        batch_.hasInitialEnded = true;
        return;
    }

    Allocator& allocator = detail::IgnisAllocator();
    const bool hasTiles = event.kind == BakePreviewEventKind::Tiles;
    auto name = hasTiles ? ignis::BakePreviewTilesFileName(event.number, allocator)
                         : ignis::BakePreviewVolumeFileName(event.number, allocator);
    if (!name) {
        Stop(name.Error());
        return;
    }

    auto path = TryFormat(allocator, "{}/{}", directory_.View(), name.Value().View());
    if (!path) {
        Stop(path.Error());
        return;
    }

    const StringView file = path.Value().View();
    const bool isDropped = cancel_.IsCancellationRequested() || IsClosed();
    const auto received = isDropped  ? Result<void>::Success()
                          : hasTiles ? ReceiveTiles(file)
                                     : ReceiveVolume(file);
    // 지우지 않으면 worker가 밀린 것으로 보고 가운데 구간을 내지 않는다. 지우지 못한 것은 굽기가
    // 끝날 때 폴더와 함께 지운다.
    (void)platform::PhysicalFileSystem().Delete(file.Data(), file.ByteCount());
    if (received) {
        return;
    }

    if (received.Error() == ErrorCode::OutOfMemory) {
        Stop(ErrorCode::OutOfMemory);
        return;
    }

    if (!hasWarned_) {
        hasWarned_ = true;
        Log::Warning(BakePreviewReceiver_cpp::LogIgnisPreview,
                     "The lighting preview file {Path} could not be read: {Error}; the bake "
                     "continues and the preview of its tiles comes later",
                     file, ErrorCodeName(received.Error()));
    }
}

Result<void> BakePreviewReceiver::ReceiveTiles(StringView path) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    Array<uint8> bytes(allocator);
    bool isFound = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path,
                                  ignis::MaxBakePreviewFileBytes(), bytes, isFound);
        !read || !isFound) {
        return Result<void>::Failure(read ? ErrorCode::NotFound : read.Error());
    }

    auto file = ignis::ReadBakePreviewFile(bytes.View(), sceneRevision_, scene_->allocations.View(),
                                           allocator);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    // 일부만 받지 않도록 먼저 모두 본다. 하늘 가림이 없는 tile을 그리면 그 자리에 앞의 값이 남는다.
    const bool hasSkyOcclusion = ignis::LightmapLayersOf(*scene_).skyOcclusion;
    Array<ignis::BakePreviewTile>& tiles = file.Value().tiles;
    Array<uint32> units(allocator);
    for (const ignis::BakePreviewTile& tile : tiles) {
        const uint32 unit = layout_->FindUnit(tile);
        if (unit == ignis::BakeNoIndex || tile.skyOcclusion.IsEmpty() == hasSkyOcclusion) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto pushed = units.TryPushBack(unit); !pushed) {
            return pushed;
        }
    }

    platform::LockGuard lock(mutex_);
    if (isClosed_) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < tiles.Size(); ++index) {
        if (auto kept = Keep(units[index], Move(tiles[index])); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> BakePreviewReceiver::Keep(uint32 unit, ignis::BakePreviewTile&& tile) noexcept {
    uint32& slot = slots_[unit];
    if (slot != ignis::BakeNoIndex) {
        batch_.tiles[slot] = Move(tile);
        return Result<void>::Success();
    }

    const auto next = static_cast<uint32>(batch_.tiles.Size());
    if (auto reserved = batch_.units.TryReserve(next + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = batch_.tiles.TryPushBack(Move(tile)); !pushed) {
        return pushed;
    }

    slot = next;
    return batch_.units.TryPushBack(unit);
}

Result<void> BakePreviewReceiver::ReceiveVolume(StringView path) noexcept {
    auto file = bake_publish::ReadVolumeFile(*scene_, sceneRevision_, path);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    auto volume = MakePreviewVolume(file.Value().baked);
    if (!volume) {
        return Result<void>::Failure(volume.Error());
    }

    // 앞의 것은 잠금을 놓은 뒤 사라진다.
    SharedPtr<const LightmapPreviewVolume> previous;
    platform::LockGuard lock(mutex_);
    if (!isClosed_) {
        previous = Move(batch_.volume);
        batch_.volume = Move(volume.Value());
    }

    return Result<void>::Success();
}

void BakePreviewReceiver::Take(BakePreviewBatch& out) noexcept {
    out = BakePreviewBatch();
    platform::LockGuard lock(mutex_);
    for (const uint32 unit : batch_.units) {
        slots_[unit] = ignis::BakeNoIndex;
    }

    out = Move(batch_);
    batch_ = BakePreviewBatch();
    batch_.hasInitialEnded = out.hasInitialEnded;
    batch_.hasStopped = out.hasStopped;
    batch_.error = out.error;
}

void BakePreviewReceiver::Close() noexcept {
    BakePreviewBatch dropped;
    platform::LockGuard lock(mutex_);
    isClosed_ = true;
    dropped = Move(batch_);
    batch_ = BakePreviewBatch();
}

void BakePreviewReceiver::Stop(ErrorCode error) noexcept {
    platform::LockGuard lock(mutex_);
    if (!batch_.hasStopped) {
        batch_.hasStopped = true;
        batch_.error = error;
    }
}

bool BakePreviewReceiver::IsClosed() noexcept {
    platform::LockGuard lock(mutex_);
    return isClosed_;
}

} // namespace rocks::bake_preview
