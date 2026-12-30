#include <ShaderCompiler/DevelopmentShaderStatistics.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Clock.h>

// 셰이더 명령 수를 묻고 받는 표(Docs/Design/ShaderSystem 16.3절 SSD104)다. 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::shader {

namespace {

constexpr uint64 StatisticsNanosecondsPerMillisecond = 1'000'000;

// left의 정점 입력이 모두 right에 있는가다.
bool HoldsVertexInputs(Span<const VertexInputTypeId> left,
                       Span<const VertexInputTypeId> right) noexcept {
    for (const VertexInputTypeId input : left) {
        bool isFound = false;
        for (const VertexInputTypeId other : right) {
            isFound = isFound || input == other;
        }

        if (!isFound) {
            return false;
        }
    }

    return true;
}

} // namespace

bool ShaderStatisticsRequest::IsSame(const ShaderStatisticsRequest& other) const noexcept {
    if (!(bundle->shaderSetId == other.bundle->shaderSetId) ||
        !(bundle->formatId.View() == other.bundle->formatId.View()) ||
        renderPaths != other.renderPaths || slots.Size() != other.slots.Size() ||
        !HoldsVertexInputs(bundle->vertexInputTypes.View(),
                           other.bundle->vertexInputTypes.View()) ||
        !HoldsVertexInputs(other.bundle->vertexInputTypes.View(),
                           bundle->vertexInputTypes.View())) {
        return false;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        if (!(slots[index] == other.slots[index])) {
            return false;
        }
    }

    return true;
}

bool ShaderStatisticsAnswer::IsFinal() const noexcept {
    if (error != ErrorCode::None) {
        return false;
    }

    for (const MaterialShaderSlotResult& slot : report.slots) {
        if (slot.status == MaterialShaderSlotStatus::NotCompiled) {
            return false;
        }
    }

    return true;
}

DevelopmentShaderStatisticsTable::DevelopmentShaderStatisticsTable(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

uint64 DevelopmentShaderStatisticsTable::AddClient() noexcept {
    platform::LockGuard lock(gate_);
    return ++lastClient_;
}

void DevelopmentShaderStatisticsTable::RemoveClient(uint64 client) noexcept {
    // 요청과 답은 잠금 밖에서 놓는다.
    Array<Entry> released(allocator_);
    platform::LockGuard lock(gate_);
    NoteChanged();
    Array<Entry> kept(allocator_);
    if (!kept.TryReserve(entries_.Size())) {
        // 옮길 자리가 없으면 제자리에서 지운다.
        for (usize index = entries_.Size(); index > 0; --index) {
            if (entries_[index - 1].client == client) {
                (void)entries_.TryRemoveAt(index - 1);
            }
        }

        return;
    }

    for (Entry& entry : entries_) {
        if (entry.client != client) {
            (void)kept.TryPushBack(entry);
        }
    }

    released = Move(entries_);
    entries_ = Move(kept);
}

Result<void> DevelopmentShaderStatisticsTable::Submit(
    uint64 client, Span<const SharedPtr<const ShaderStatisticsRequest>> requests) noexcept {
    if (client == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SharedPtr<const ShaderStatisticsRequest>& request : requests) {
        if (!request || !request->bundle || request->renderPaths == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<Entry> next(allocator_);
    platform::LockGuard lock(gate_);
    if (!next.TryReserve(entries_.Size() + requests.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const Entry& entry : entries_) {
        if (entry.client != client) {
            (void)next.TryPushBack(entry);
        }
    }

    for (const SharedPtr<const ShaderStatisticsRequest>& request : requests) {
        Entry entry{.client = client, .request = request, .answer = nullptr};
        for (const Entry& known : entries_) {
            if (known.answer && known.answer->IsFinal() && known.request->IsSame(*request)) {
                entry.answer = known.answer;
                break;
            }
        }

        (void)next.TryPushBack(Move(entry));
    }

    // 앞 목록은 잠금을 푼 뒤 next와 함께 사라진다.
    Array<Entry> released = Move(entries_);
    entries_ = Move(next);
    next = Move(released);
    NoteChanged();
    return Result<void>::Success();
}

SharedPtr<const ShaderStatisticsAnswer>
DevelopmentShaderStatisticsTable::Find(const ShaderStatisticsRequest& request) const noexcept {
    platform::LockGuard lock(gate_);
    for (const Entry& entry : entries_) {
        if (entry.answer && entry.request->IsSame(request)) {
            return entry.answer;
        }
    }

    return nullptr;
}

uint64 DevelopmentShaderStatisticsTable::Revision() const noexcept {
    platform::LockGuard lock(gate_);
    return revision_;
}

bool DevelopmentShaderStatisticsTable::WaitForChange(uint64 afterRevision,
                                                     uint32 timeoutMilliseconds) const noexcept {
    const uint64 deadline =
        platform::MonotonicNanoseconds() +
        static_cast<uint64>(timeoutMilliseconds) * StatisticsNanosecondsPerMillisecond;
    platform::LockGuard lock(gate_);
    while (revision_ <= afterRevision) {
        const uint64 now = platform::MonotonicNanoseconds();
        if (now >= deadline) {
            return false;
        }

        const uint64 remaining = (deadline - now + StatisticsNanosecondsPerMillisecond - 1) /
                                 StatisticsNanosecondsPerMillisecond;
        (void)changed_.Wait(gate_, static_cast<uint32>(remaining));
    }

    return true;
}

bool DevelopmentShaderStatisticsTable::IsServed() const noexcept {
    platform::LockGuard lock(gate_);
    return isServed_;
}

void DevelopmentShaderStatisticsTable::SetServed(bool isServed) noexcept {
    platform::LockGuard lock(gate_);
    if (isServed_ != isServed) {
        isServed_ = isServed;
        NoteChanged();
    }
}

Optional<ShaderStatisticsTicket> DevelopmentShaderStatisticsTable::Next() const noexcept {
    platform::LockGuard lock(gate_);
    for (const Entry& entry : entries_) {
        if (!entry.answer) {
            return ShaderStatisticsTicket{.request = entry.request,
                                          .sourceGeneration = sourceGeneration_};
        }
    }

    return {};
}

Result<void> DevelopmentShaderStatisticsTable::Complete(
    const ShaderStatisticsTicket& ticket, SharedPtr<const ShaderStatisticsAnswer> answer) noexcept {
    if (!ticket.request || !answer) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    if (ticket.sourceGeneration != sourceGeneration_) {
        return Result<void>::Success();
    }

    bool isAsked = false;
    for (Entry& entry : entries_) {
        const bool isOpen = !entry.answer || !entry.answer->IsFinal();
        if (isOpen && entry.request->IsSame(*ticket.request)) {
            entry.answer = answer;
            isAsked = true;
        }
    }

    if (isAsked) {
        NoteChanged();
    }

    return Result<void>::Success();
}

void DevelopmentShaderStatisticsTable::Invalidate() noexcept {
    platform::LockGuard lock(gate_);
    ++sourceGeneration_;
    bool isDropped = false;
    for (Entry& entry : entries_) {
        isDropped = isDropped || entry.answer;
        entry.answer = nullptr;
    }

    if (isDropped) {
        NoteChanged();
    }
}

void DevelopmentShaderStatisticsTable::NoteChanged() noexcept {
    ++revision_;
    changed_.NotifyAll();
}

DevelopmentShaderStatisticsTable& DevelopmentShaderStatistics() noexcept {
    // 모듈 시작 hook보다 먼저 쓰일 수 있어 함수 안 정적 객체로 둔다. 할당자가 먼저 만들어져 나중에
    // 사라진다.
    static SystemAllocator allocator;
    static DevelopmentShaderStatisticsTable table(allocator);
    return table;
}

} // namespace rocks::shader
