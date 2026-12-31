#include "BakePreviewPublisher.h"

#include <IgnisCore/Worker/BakeWorkerFiles.h>

namespace rocks::ignis {

namespace BakePreviewPublisher_cpp {

// 부모가 지우지 않은 파일이 이보다 많으면 밀린 것이다.
constexpr usize MaxLeftFiles = 4;

Result<String> FileName(BakePreviewEventKind kind, uint32 number, Allocator& allocator) noexcept {
    return kind == BakePreviewEventKind::Volume ? BakePreviewVolumeFileName(number, allocator)
                                                : BakePreviewTilesFileName(number, allocator);
}

} // namespace BakePreviewPublisher_cpp

ErrorCode BakePreviewPublisher::WriteTiles(Span<const uint8> bytes) noexcept {
    return Write(BakePreviewEventKind::Tiles, bytes);
}

ErrorCode BakePreviewPublisher::WriteVolume(Span<const uint8> bytes) noexcept {
    const ErrorCode error = Write(BakePreviewEventKind::Volume, bytes);
    volumeCount_ += error == ErrorCode::None ? 1 : 0;
    return error;
}

ErrorCode BakePreviewPublisher::Write(BakePreviewEventKind kind, Span<const uint8> bytes) noexcept {
    ++lastNumber_;
    if (lastNumber_ == hooks_.failPreviewWrite) {
        return ErrorCode::IoError;
    }

    if (lastNumber_ == hooks_.cancelPreviewWrite) {
        return ErrorCode::Cancelled;
    }

    auto name = BakePreviewPublisher_cpp::FileName(kind, lastNumber_, allocator_);
    if (!name) {
        return name.Error();
    }

    if (!left_.TryPushBack(WrittenFile{kind, lastNumber_})) {
        return ErrorCode::OutOfMemory;
    }

    if (const ErrorCode error = store_.WritePreview(name.Value().View(), bytes, allocator_);
        error != ErrorCode::None) {
        return error;
    }

    ++writtenCount_;
    link_->Notify(BakePreviewEvent{kind, lastNumber_});
    return ErrorCode::None;
}

bool BakePreviewPublisher::IsBehind() noexcept {
    using namespace BakePreviewPublisher_cpp;
    usize kept = 0;
    usize seen = 0;
    while (seen < left_.Size() && kept <= MaxLeftFiles) {
        const WrittenFile file = left_[seen];
        auto name = FileName(file.kind, file.number, allocator_);
        // 이름을 만들 메모리도 없으면 남은 것으로 본다.
        if (!name || store_.HasPreview(name.Value().View(), allocator_)) {
            left_[kept] = file;
            ++kept;
        }

        ++seen;
    }

    (void)left_.TryRemoveAt(kept, seen - kept);
    return kept > MaxLeftFiles;
}

void BakePreviewPublisher::FinishDraft() noexcept {
    if (isActive_) {
        link_->Notify(BakePreviewEvent{BakePreviewEventKind::Initial, volumeCount_});
    }
}

void BakePreviewPublisher::Stop() noexcept {
    if (isActive_) {
        isActive_ = false;
        link_->Notify(BakePreviewEvent{BakePreviewEventKind::Stopped, 0});
    }
}

} // namespace rocks::ignis
