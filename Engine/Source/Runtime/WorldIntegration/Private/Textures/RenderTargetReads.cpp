#include <Core/Move.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks {

RenderTargetReadQueue::RenderTargetReadQueue(Allocator& allocator,
                                             render::RenderLane& lane) noexcept
    : lane_(lane), entries_(allocator) {
}

RenderTargetReadQueue::~RenderTargetReadQueue() noexcept {
    Shutdown();
}

Result<uint64> RenderTargetReadQueue::Request(render::RenderHandle texture,
                                              const graphics::TextureDesc& desc, uint32 mipLevel,
                                              uint32 layer) noexcept {
    if (shutDown_) {
        return Result<uint64>::Failure(ErrorCode::ShuttingDown);
    }

    if (mipLevel >= desc.mipLevels || layer >= graphics::TextureMipImageCount(desc, mipLevel)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 width = desc.width >> mipLevel;
    const uint32 height = desc.height >> mipLevel;
    Entry entry;
    entry.number = nextNumber_;
    entry.texture = texture;
    entry.mipLevel = mipLevel;
    entry.layer = layer;
    entry.result.width = width == 0 ? 1 : width;
    entry.result.height = height == 0 ? 1 : height;
    entry.result.format = desc.format;
    entry.result.rowBytes =
        entry.result.width * graphics::GetPixelFormatInfo(desc.format).blockBytes;
    if (auto added = entries_.TryPushBack(Move(entry)); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(nextNumber_++);
}

Result<uint64> RenderTargetReadQueue::RequestHeld(render::RenderHandle texture,
                                                  const graphics::TextureDesc& desc,
                                                  uint32 mipLevel, uint32 layer) noexcept {
    auto number = Request(texture, desc, mipLevel, layer);
    if (number) {
        entries_.Last().state = State::Held;
    }

    return number;
}

Result<void> RenderTargetReadQueue::PostHeld(uint64 number) noexcept {
    for (Entry& entry : entries_) {
        if (entry.number != number) {
            continue;
        }

        if (entry.state == State::Held) {
            Post(entry);
        }

        return entry.state == State::Failed ? Result<void>::Failure(entry.error)
                                            : Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> RenderTargetReadQueue::Check(uint64 number) const noexcept {
    using Checked = Result<void>;
    if (shutDown_) {
        return Checked::Failure(ErrorCode::ShuttingDown);
    }

    for (const Entry& entry : entries_) {
        if (entry.number != number) {
            continue;
        }

        switch (entry.state) {
        case State::Done:
            return Checked::Success();
        case State::Failed:
            return Checked::Failure(entry.error);
        default:
            return Checked::Failure(ErrorCode::NotReady);
        }
    }

    return Checked::Failure(ErrorCode::NotFound);
}

void RenderTargetReadQueue::Post(Entry& entry) noexcept {
    auto posted =
        lane_.RequestReadback(entry.texture, RenderTargetReadbackTag, entry.mipLevel, entry.layer);
    entry.state = posted ? State::Posted : State::Failed;
    if (posted) {
        entry.readback = posted.Value();
    } else {
        entry.error = posted.Error();
    }
}

void RenderTargetReadQueue::PostAll() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Queued) {
            Post(entry);
        }
    }
}

void RenderTargetReadQueue::PostReadsOf(render::RenderHandle texture) noexcept {
    for (Entry& entry : entries_) {
        if (entry.texture != texture) {
            continue;
        }

        if (entry.state == State::Queued) {
            Post(entry);
        } else if (entry.state == State::Held) {
            // 앞선 쓰기가 끝나기 전에 텍스처가 없어진다. 지금 읽으면 틀린 내용이다.
            entry.error = ErrorCode::StaleHandle;
            entry.state = State::Failed;
        }
    }
}

void RenderTargetReadQueue::AdvanceFrame() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Queued && entry.waitedFrame) {
            Post(entry);
        }

        entry.waitedFrame = true;
    }
}

void RenderTargetReadQueue::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
            notice.value != RenderTargetReadbackTag) {
            continue;
        }

        for (Entry& entry : entries_) {
            if (entry.state != State::Posted || entry.readback != notice.frame) {
                continue;
            }

            if (notice.error == ErrorCode::None) {
                Receive(entry, lane_.TakeReadback(entry.readback));
            } else {
                entry.error = notice.error;
                entry.state = State::Failed;
            }

            break;
        }
    }

    // 버린 통지에 이 줄의 결과가 있었을 수 있다. 결과가 왔는지는 lane에 물어야 안다. 결과가 없으면
    // 실패가 버려진 것인지 아직 오지 않은 것인지 알 수 없으므로 기다리지 않고 실패로 끝낸다.
    const uint64 dropped = lane_.Notices().Dropped();
    if (dropped == noticesDropped_) {
        return;
    }

    noticesDropped_ = dropped;
    for (Entry& entry : entries_) {
        if (entry.state != State::Posted) {
            continue;
        }

        if (auto pixels = lane_.TakeReadback(entry.readback); pixels) {
            Receive(entry, Move(pixels));
        } else {
            lane_.CancelReadback(entry.readback);
            entry.error = ErrorCode::OutOfMemory;
            entry.state = State::Failed;
        }
    }
}

void RenderTargetReadQueue::Receive(Entry& entry, Result<render::RenderBlob>&& pixels) noexcept {
    if (!pixels) {
        entry.error = pixels.Error();
    } else if (pixels.Value().Size() !=
               static_cast<uint64>(entry.result.rowBytes) * entry.result.height) {
        entry.error = ErrorCode::CorruptData;
    } else {
        entry.result.pixels = Move(pixels.Value());
    }

    entry.state = entry.error == ErrorCode::None ? State::Done : State::Failed;
}

Result<RenderTargetRead> RenderTargetReadQueue::Take(uint64 number) noexcept {
    using Taken = Result<RenderTargetRead>;
    if (shutDown_) {
        return Taken::Failure(ErrorCode::ShuttingDown);
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (entry.number != number) {
            continue;
        }

        if (entry.state != State::Done && entry.state != State::Failed) {
            return Taken::Failure(ErrorCode::NotReady);
        }

        Taken taken = entry.state == State::Done ? Taken::Success(Move(entry.result))
                                                 : Taken::Failure(entry.error);
        (void)entries_.TryRemoveAt(index);
        return taken;
    }

    return Taken::Failure(ErrorCode::NotFound);
}

void RenderTargetReadQueue::Cancel(uint64 number) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.number == number) {
            if (entry.state == State::Posted) {
                lane_.CancelReadback(entry.readback);
            }

            (void)entries_.TryRemoveAt(index);
            return;
        }
    }
}

void RenderTargetReadQueue::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    for (const Entry& entry : entries_) {
        if (entry.state == State::Posted) {
            lane_.CancelReadback(entry.readback);
        }
    }

    entries_.Clear();
}

} // namespace rocks
