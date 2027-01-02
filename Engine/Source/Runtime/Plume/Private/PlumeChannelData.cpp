#include <Plume/PlumeChannelData.h>

#include <Core/Error.h>
#include <Platform/Memory.h>

namespace rocks {

PlumeChannelData::PlumeChannelData(Allocator& allocator,
                                   SharedPtr<const PlumeChannelLayout> layout) noexcept
    : allocator_(&allocator), layout_(Move(layout)), game_(allocator, layout_),
      gamePrevious_(allocator, layout_), cpu_(allocator, layout_), cpuPrevious_(allocator, layout_),
      gpu_(allocator, layout_), pending_(allocator) {
}

const PlumeChannelLayout& PlumeChannelData::Layout() const noexcept {
    return *layout_;
}

const SharedPtr<const PlumeChannelLayout>& PlumeChannelData::LayoutRef() const noexcept {
    return layout_;
}

void PlumeChannelData::BeginFrame(bool keepPrevious) noexcept {
    if (keepPrevious) {
        game_.SwapWith(gamePrevious_);
        cpu_.SwapWith(cpuPrevious_);
    } else {
        gamePrevious_.Clear();
        cpuPrevious_.Clear();
    }

    game_.Clear();
    cpu_.Clear();
    gpu_.Clear();
    ++generation_;
}

Result<PlumeChannelData::WriteSpan>
PlumeChannelData::TryBeginWrite(usize count, PlumeChannelVisibility visibility,
                                uint32 source) noexcept {
    using Out = Result<WriteSpan>;
    if (count == 0 || !PlumeChannelVisibilityValid(visibility) ||
        visibility == PlumeChannelVisibility::None || source >= PlumeChannelSourceCount) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const bool join = !pending_.IsEmpty() &&
                      pending_[pending_.Size() - 1].visibility == visibility &&
                      pending_[pending_.Size() - 1].source == source;
    if (!join) {
        auto added = pending_.TryEmplaceBack(*allocator_, layout_);
        if (!added) {
            return Out::Failure(added.Error());
        }

        added.Value()->visibility = visibility;
        added.Value()->source = source;
    }

    const usize request = pending_.Size() - 1;
    auto first = pending_[request].elements.TryGrow(count);
    if (!first) {
        if (!join) {
            // 새로 연 빈 요청을 되돌린다(줄이기는 실패하지 않는다).
            static_cast<void>(pending_.TryPopBack());
        }

        return Out::Failure(first.Error());
    }

    WriteSpan span;
    span.request = request;
    span.first = first.Value();
    span.count = count;
    span.generation = generation_;
    return Out::Success(span);
}

Result<void> PlumeChannelData::TryAppendStore(const PlumeChannelStore& from, usize count,
                                              PlumeChannelVisibility visibility,
                                              uint32 source) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    // 자료 layout과 같은 객체여야 한다(채널 자산이 바뀌면 자료가 새 layout으로 다시 생긴다).
    if (from.LayoutRef().Get() != layout_.Get() || count > from.Count()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto span = TryBeginWrite(count, visibility, source);
    if (!span) {
        return Result<void>::Failure(span.Error());
    }

    // 잡은 자리에 열마다 옮긴다(TryBeginWrite가 0으로 채운 자리 — 줄이기 없이 덮는다).
    const Span<const PlumeChannelLayoutVariable> variables = layout_->Variables();
    PlumeChannelStore& elements = pending_[span.Value().request].elements;
    for (usize index = 0; index < variables.Size(); ++index) {
        const PlumeChannelSlot slot{static_cast<uint32>(index)};
        platform::MemoryCopy(elements.Element(slot, span.Value().first), from.Element(slot, 0),
                             count * variables[index].elementBytes);
    }

    return Result<void>::Success();
}

bool PlumeChannelData::IsCurrent(const WriteSpan& span) const noexcept {
    return span.generation == generation_ && span.request < pending_.Size();
}

uint8* PlumeChannelData::PendingElement(const WriteSpan& span, PlumeChannelSlot slot,
                                        usize index) noexcept {
    return pending_[span.request].elements.Element(slot, span.first + index);
}

PlumeChannelConsumed PlumeChannelData::Consume() noexcept {
    PlumeChannelConsumed consumed;
    consumed.gameFirst = game_.Count();
    usize done = 0;
    for (; done < pending_.Size(); ++done) {
        const Request& request = pending_[done];
        const usize count = request.elements.Count();
        const bool toGame = PlumeChannelVisibleTo(request.visibility, PlumeChannelVisibility::Game);
        const bool toCpu = PlumeChannelVisibleTo(request.visibility, PlumeChannelVisibility::Cpu);
        const bool toGpu = PlumeChannelVisibleTo(request.visibility, PlumeChannelVisibility::Gpu);
        // 셋 모두 자리를 먼저 잡는다. 하나라도 실패하면 이 요청은 어디에도 붙이지 않는다.
        if ((toGame && !game_.TryReserveMore(count)) || (toCpu && !cpu_.TryReserveMore(count)) ||
            (toGpu && !gpu_.TryReserveMore(count))) {
            consumed.outOfMemory = true;
            break;
        }

        // 자리를 잡았으므로 붙이기는 실패하지 않는다.
        if (toGame) {
            static_cast<void>(game_.TryAppend(request.elements, 0, count));
        }

        if (toCpu) {
            static_cast<void>(cpu_.TryAppend(request.elements, 0, count));
        }

        if (toGpu) {
            static_cast<void>(gpu_.TryAppend(request.elements, 0, count));
        }

        consumed.sourceElements[request.source] += count;
    }

    // 붙인 요청을 앞에서 지운다(지우기는 실패하지 않는다).
    if (done != 0) {
        static_cast<void>(pending_.TryRemoveAt(0, done));
    }

    for (const Request& left : pending_) {
        consumed.pendingElements += left.elements.Count();
    }

    consumed.requests = done;
    consumed.gameCount = game_.Count() - consumed.gameFirst;
    ++generation_;
    return consumed;
}

bool PlumeChannelData::HasPending() const noexcept {
    return !pending_.IsEmpty();
}

usize PlumeChannelData::PendingElementCount() const noexcept {
    usize count = 0;
    for (const Request& request : pending_) {
        count += request.elements.Count();
    }

    return count;
}

const PlumeChannelStore& PlumeChannelData::Game(bool previousFrame) const noexcept {
    return previousFrame ? gamePrevious_ : game_;
}

const PlumeChannelStore& PlumeChannelData::Cpu(bool previousFrame) const noexcept {
    return previousFrame ? cpuPrevious_ : cpu_;
}

const PlumeChannelStore& PlumeChannelData::Gpu() const noexcept {
    return gpu_;
}

uint64 PlumeChannelData::Generation() const noexcept {
    return generation_;
}

} // namespace rocks
