#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Platform/Memory.h>
#include <Plume/PlumeLimits.h>
#include <Plume/ParticleSet.h>

namespace rocks {

namespace {

constexpr int32 InitialBuffers = 2;

// source의 from행을 destination의 to행으로 복사한다(모든 성분 종류).
void CopyParticleRow(const PlumeDataSetLayout& layout, const ParticleBuffer& source, int32 from,
                     ParticleBuffer& destination, int32 to) noexcept {
    const usize fromRow = static_cast<usize>(from);
    const usize toRow = static_cast<usize>(to);
    for (uint32 component = 0; component < layout.FloatComponentCount(); ++component) {
        destination.FloatComponent(component)[toRow] = source.FloatComponent(component)[fromRow];
    }

    for (uint32 component = 0; component < layout.Int32ComponentCount(); ++component) {
        destination.Int32Component(component)[toRow] = source.Int32Component(component)[fromRow];
    }

    for (uint32 component = 0; component < layout.HalfComponentCount(); ++component) {
        destination.HalfComponent(component)[toRow] = source.HalfComponent(component)[fromRow];
    }
}

} // namespace

ParticleSet::ParticleSet() noexcept
    : buffers_(detail::PlumeAllocator()), freeIds_(detail::PlumeAllocator()),
      spawnedIds_(detail::PlumeAllocator()) {
}

ParticleSet::~ParticleSet() noexcept {
    ReleaseBuffers();
}

Result<void> ParticleSet::Init(const PlumeDataSetLayout& layout) noexcept {
    ReleaseBuffers();
    layout_ = &layout;
    if (auto reserved = buffers_.TryReserve(InitialBuffers); !reserved) {
        return reserved;
    }

    for (int32 index = 0; index < InitialBuffers; ++index) {
        auto created = ParticleBuffer::Create(layout);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        (void)buffers_.TryPushBack(created.Value());
    }

    return ResetBuffers();
}

const PlumeDataSetLayout* ParticleSet::Layout() const noexcept {
    return layout_;
}

Result<ParticleBuffer*> ParticleSet::BeginSimulate(bool resetDestination,
                                                   bool clearSpawnedIds) noexcept {
    if (layout_ == nullptr || destination_ != nullptr) {
        return Result<ParticleBuffer*>::Failure(ErrorCode::WrongContext);
    }

    auto acquired = AcquireFreeBuffer();
    if (!acquired) {
        return acquired;
    }

    destination_ = acquired.Value();
    if (resetDestination) {
        destination_->SetInstanceCount(0);
    }

    // 생성 수는 프레임 처음 0이고, 같은 프레임 처리기 버퍼는 주 패스 값을 이어받는다(09.16.3절).
    if (clearSpawnedIds) {
        spawnedCount_ = 0;
        destination_->spawnedCount_ = 0;
    } else {
        destination_->spawnedCount_ = current_ != nullptr ? current_->spawnedCount_ : 0;
    }

    return Result<ParticleBuffer*>::Success(destination_);
}

void ParticleSet::EndSimulate(bool setCurrent) noexcept {
    if (destination_ == nullptr) {
        return;
    }

    if (idUpdateOpen_) {
        Log::Error(LogPlume,
                   "EndSimulate called while the persistent ID update is open; closing it "
                   "(call EndIdUpdate after the last script run)");
        EndIdUpdate();
    }

    if (setCurrent) {
        current_ = destination_;
    }

    destination_ = nullptr;
}

Result<void> ParticleSet::Allocate(int32 count, bool maintainExisting) noexcept {
    if (destination_ == nullptr || idUpdateOpen_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (count < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (count > PlumeMaxCpuParticlesPerEmitter) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto allocated = destination_->Allocate(count); !allocated) {
        return allocated;
    }

    if (maintainExisting && current_ != nullptr && current_ != destination_) {
        const int32 rows = current_->InstanceCount() < count ? current_->InstanceCount() : count;
        for (uint32 component = 0; component < layout_->FloatComponentCount() && rows > 0;
             ++component) {
            platform::MemoryCopy(destination_->FloatComponent(component),
                                 current_->FloatComponent(component),
                                 static_cast<usize>(rows) * sizeof(float));
        }

        for (uint32 component = 0; component < layout_->Int32ComponentCount() && rows > 0;
             ++component) {
            platform::MemoryCopy(destination_->Int32Component(component),
                                 current_->Int32Component(component),
                                 static_cast<usize>(rows) * sizeof(int32));
        }

        for (uint32 component = 0; component < layout_->HalfComponentCount() && rows > 0;
             ++component) {
            platform::MemoryCopy(destination_->HalfComponent(component),
                                 current_->HalfComponent(component),
                                 static_cast<usize>(rows) * sizeof(uint16));
        }

        destination_->SetInstanceCount(rows);
    }

    if (!layout_->RequiresPersistentIds()) {
        return Result<void>::Success();
    }

    const int32 usedIds = maxUsedId_ + 1;
    int32 required = count > usedIds ? count : usedIds;
    if (required > idTableSize_) {
        // free 목록은 ID 표 전체를 담을 수 있어야 한다(이번 프레임 모두 죽는 경우).
        if (auto resized = freeIds_.TryResize(static_cast<usize>(required)); !resized) {
            return resized;
        }

        // 큰 ID부터 넣어 작은 ID부터 나가게 한다(acquire_id는 목록 끝에서 가져간다).
        for (int32 id = required - 1; id >= idTableSize_; --id) {
            freeIds_[static_cast<usize>(freeCount_++)] = id;
        }

        idTableSize_ = required;
    } else {
        required = idTableSize_;
    }

    // 지난 프레임에 죽은 입자의 낡은 항목이 남지 않게 −1로 채운다. 산 ID는 실행이 채운다.
    if (auto resized = destination_->ResizeIdTable(required); !resized) {
        return resized;
    }

    maxUsedId_ = -1;
    return Result<void>::Success();
}

ParticleBuffer* ParticleSet::CurrentData() noexcept {
    return current_;
}

const ParticleBuffer* ParticleSet::CurrentData() const noexcept {
    return current_;
}

ParticleBuffer* ParticleSet::DestinationData() noexcept {
    return destination_;
}

int32 ParticleSet::BufferCount() const noexcept {
    return static_cast<int32>(buffers_.Size());
}

PlumeVmDataSetBinding ParticleSet::MakeVmBinding(int32 outputOffset, bool readCurrent) noexcept {
    return MakeVmBinding(0, outputOffset,
                         readCurrent ? ParticleBindingInput::Current : ParticleBindingInput::None);
}

PlumeVmDataSetBinding ParticleSet::MakeVmBinding(int32 inputOffset, int32 outputOffset,
                                                 ParticleBindingInput input) noexcept {
    PlumeVmDataSetBinding binding;
    const ParticleBuffer* source = input == ParticleBindingInput::Current       ? current_
                                   : input == ParticleBindingInput::Destination ? destination_
                                                                                : nullptr;
    if (source != nullptr) {
        binding.inputFloat = source->FloatColumns();
        binding.inputInt32 = source->Int32Columns();
        binding.inputHalf = source->HalfColumns();
        binding.inputOffset = inputOffset;
        binding.inputRowCount = input == ParticleBindingInput::Destination
                                    ? source->AllocatedCount()
                                    : source->InstanceCount();
    }

    binding.outputFloat = destination_->FloatColumns();
    binding.outputInt32 = destination_->Int32Columns();
    binding.outputHalf = destination_->HalfColumns();
    binding.outputOffset = outputOffset;
    binding.outputCapacity = destination_->AllocatedCount();
    if (layout_->RequiresPersistentIds() && idUpdateOpen_) {
        binding.ids = &vmIds_;
    }

    return binding;
}

Result<void> ParticleSet::MakeCurrentWritable() noexcept {
    if (layout_ == nullptr || destination_ != nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (current_ == nullptr || !current_->IsBeingRead()) {
        return Result<void>::Success();
    }

    // 생성 ID 목록·생성 수(BeginSimulate 거짓)와 영속 ID 표·MaxUsedId(Allocate가 −1로 채움)를
    // 지킨다. 이 복사는 시뮬레이션이 아니라 ID를 다시 채우는 실행이 없다(09.16.3절).
    const int32 rows = current_->InstanceCount();
    const int32 usedId = maxUsedId_;
    ParticleBuffer* source = current_;
    if (auto begun = BeginSimulate(true, false); !begun) {
        return Result<void>::Failure(begun.Error());
    }

    if (auto allocated = Allocate(rows, true); !allocated) {
        EndSimulate(false);
        return allocated;
    }

    if (layout_->RequiresPersistentIds()) {
        const Span<const int32> from = source->IdToIndex();
        Span<int32> to = destination_->MutableIdToIndex();
        const usize count = from.Size() < to.Size() ? from.Size() : to.Size();
        if (count != 0) {
            platform::MemoryCopy(to.Data(), from.Data(), count * sizeof(int32));
        }

        maxUsedId_ = usedId;
    }

    SetDestinationCount(rows);
    EndSimulate();
    return Result<void>::Success();
}

Result<void> ParticleSet::RemoveRowSwap(int32 row) noexcept {
    if (layout_ == nullptr || destination_ != nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (layout_->RequiresPersistentIds()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (current_ == nullptr || row < 0 || row >= current_->InstanceCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 last = current_->InstanceCount() - 1;
    if (!current_->IsBeingRead()) {
        CopyParticleRow(*layout_, *current_, last, *current_, row);
        current_->SetInstanceCount(last);
        // 생성 수는 남은 행 수를 넘지 않는다(복사하는 길의 SetDestinationCount와 같다 — 09.16.3절).
        if (current_->spawnedCount_ > last) {
            current_->spawnedCount_ = last;
        }

        return Result<void>::Success();
    }

    // 읽는 쪽이 있는 버퍼는 바꾸지 않는다: 앞 last행을 새 버퍼에 복사하고 지운 자리에 마지막 행을
    // 둔다.
    ParticleBuffer* source = current_;
    if (auto begun = BeginSimulate(); !begun) {
        return Result<void>::Failure(begun.Error());
    }

    // 생성 수를 옮긴다(SetDestinationCount가 남은 행 수로 줄인다 — 09.16.3절).
    destination_->spawnedCount_ = source->spawnedCount_;
    if (auto allocated = Allocate(last, true); !allocated) {
        EndSimulate(false);
        return allocated;
    }

    if (row < last) {
        CopyParticleRow(*layout_, *source, last, *destination_, row);
    }

    SetDestinationCount(last);
    EndSimulate();
    return Result<void>::Success();
}

Result<int32> ParticleSet::AppendRow(const ParticleBuffer& source, int32 row) noexcept {
    using RowResult = Result<int32>;
    if (layout_ == nullptr || destination_ != nullptr) {
        return RowResult::Failure(ErrorCode::WrongContext);
    }

    if (layout_->RequiresPersistentIds()) {
        return RowResult::Failure(ErrorCode::Unsupported);
    }

    if (source.layout_ != layout_ || row < 0 || row >= source.InstanceCount()) {
        return RowResult::Failure(ErrorCode::InvalidArgument);
    }

    // source가 현재 버퍼여도 된다(쓰기 버퍼는 늘 다른 버퍼다). 이 셋의 현재 아닌 버퍼는 쓰기 버퍼로
    // 다시 쓰일 수 있어 막는다.
    if (&source != current_) {
        for (const ParticleBuffer* buffer : buffers_) {
            if (buffer == &source) {
                return RowResult::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    const int32 count = current_ != nullptr ? current_->InstanceCount() : 0;
    const int32 spawned = current_ != nullptr ? current_->spawnedCount_ : 0;
    if (auto begun = BeginSimulate(); !begun) {
        return RowResult::Failure(begun.Error());
    }

    // 생성 수를 옮긴다(09.16.3절).
    destination_->spawnedCount_ = spawned;

    if (auto allocated = Allocate(count + 1, true); !allocated) {
        EndSimulate(false);
        return RowResult::Failure(allocated.Error());
    }

    CopyParticleRow(*layout_, source, row, *destination_, count);
    SetDestinationCount(count + 1);
    EndSimulate();
    return RowResult::Success(count);
}

Result<void> ParticleSet::BeginIdUpdate(int32 spawnRows) noexcept {
    if (destination_ == nullptr || !layout_->RequiresPersistentIds() || spawnRows < 0 ||
        idUpdateOpen_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const usize needed = static_cast<usize>(spawnedCount_) + static_cast<usize>(spawnRows);
    if (needed > spawnedIds_.Size()) {
        if (auto resized = spawnedIds_.TryResize(needed); !resized) {
            return resized;
        }
    }

    vmIds_ = PlumeVmIdTable{};
    vmIds_.idToIndex = destination_->MutableIdToIndex();
    vmIds_.freeIds = Span<int32>(freeIds_.Data(), freeIds_.Size());
    vmIds_.freeCount = freeCount_;
    vmIds_.spawnedIds = Span<int32>(spawnedIds_.Data(), spawnedIds_.Size());
    vmIds_.spawnedCount = spawnedCount_;
    vmIds_.maxUsedId = maxUsedId_;
    vmIds_.acquireTag = acquireTag_;
    idUpdateOpen_ = true;
    return Result<void>::Success();
}

void ParticleSet::EndIdUpdate() noexcept {
    if (!idUpdateOpen_) {
        return;
    }

    freeCount_ = vmIds_.freeCount;
    spawnedCount_ = vmIds_.spawnedCount;
    maxUsedId_ = vmIds_.maxUsedId;
    idUpdateOpen_ = false;
}

Result<void> ParticleSet::CarryIds(uint32 idColumn, int32 rows) noexcept {
    if (destination_ == nullptr || idUpdateOpen_ || !layout_->RequiresPersistentIds() ||
        idColumn >= layout_->Int32ComponentCount() || rows < 0 ||
        rows > destination_->InstanceCount()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const int32* ids = destination_->Int32Component(idColumn);
    Span<int32> table = destination_->MutableIdToIndex();
    for (int32 row = 0; row < rows; ++row) {
        const int32 id = ids[row];
        if (id < 0 || static_cast<usize>(id) >= table.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        table[static_cast<usize>(id)] = row;
        maxUsedId_ = id > maxUsedId_ ? id : maxUsedId_;
    }

    return Result<void>::Success();
}

void ParticleSet::SetDestinationCount(int32 count) noexcept {
    destination_->SetInstanceCount(count);
    if (destination_->spawnedCount_ > count) {
        destination_->spawnedCount_ = count;
    }
}

void ParticleSet::SetDestinationSpawnedCount(int32 count) noexcept {
    destination_->spawnedCount_ = count;
}

Span<const int32> ParticleSet::FreeIds() const noexcept {
    return freeIds_.View();
}

int32 ParticleSet::FreeIdCount() const noexcept {
    return freeCount_;
}

Span<const int32> ParticleSet::SpawnedIds() const noexcept {
    return Span<const int32>(spawnedIds_.Data(), static_cast<usize>(spawnedCount_));
}

int32 ParticleSet::MaxUsedId() const noexcept {
    return maxUsedId_;
}

int32 ParticleSet::IdTableSize() const noexcept {
    return idTableSize_;
}

void ParticleSet::SetAcquireTag(int32 tag) noexcept {
    acquireTag_ = tag;
}

int32 ParticleSet::AcquireTag() const noexcept {
    return acquireTag_;
}

Result<void> ParticleSet::ResetBuffers() noexcept {
    freeIds_.Clear();
    freeCount_ = 0;
    spawnedIds_.Clear();
    spawnedCount_ = 0;
    maxUsedId_ = -1;
    idTableSize_ = 0;
    idUpdateOpen_ = false;
    current_ = nullptr;
    destination_ = nullptr;
    // 빈 현재 버퍼를 둔다(UE ResetBuffersInternal의 BeginSimulate·EndSimulate).
    auto begun = BeginSimulate(true);
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    destination_->idToIndex_.Clear();
    EndSimulate(true);
    return Result<void>::Success();
}

Result<ParticleBuffer*> ParticleSet::AcquireFreeBuffer() noexcept {
    for (ParticleBuffer* buffer : buffers_) {
        if (buffer != current_ && !buffer->IsBeingRead()) {
            return Result<ParticleBuffer*>::Success(buffer);
        }
    }

    if (buffers_.Size() >= static_cast<usize>(MaxBuffers)) {
        Log::Error(
            LogPlume,
            "Particle set ran out of buffers ({Count} are held by readers); a reader did not "
            "release its buffer",
            MaxBuffers);
        return Result<ParticleBuffer*>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = buffers_.TryEnsureCapacity(buffers_.Size() + 1); !reserved) {
        return Result<ParticleBuffer*>::Failure(reserved.Error());
    }

    auto created = ParticleBuffer::Create(*layout_);
    if (!created) {
        return created;
    }

    (void)buffers_.TryPushBack(created.Value());
    return created;
}

void ParticleSet::ReleaseBuffers() noexcept {
    for (ParticleBuffer* buffer : buffers_) {
        buffer->ReleaseReference();
    }

    buffers_.Clear();
    current_ = nullptr;
    destination_ = nullptr;
    idUpdateOpen_ = false;
}

} // namespace rocks
