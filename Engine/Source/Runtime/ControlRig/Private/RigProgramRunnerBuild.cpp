#include <ControlRig/RigProgramRunner.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 실행기를 만들고 비우는 쪽이다. 도는 쪽은 RigProgramRunner.cpp에 있다.
namespace rocks {

namespace {

// 0은 실행한 적이 없는 상태의 회차이고, 상태는 바로 앞 회차에 실행했을 때만 이어진다. 첫 실행이
// 2회차여야 0인 상태가 이어지지 않는다.
constexpr uint64 InitialEventRun = 1;

} // namespace

RigProgramRunner::RigProgramRunner(Allocator& allocator) noexcept
    : allocator_(allocator), values_(allocator), arrays_(allocator), inputs_(allocator),
      outputs_(allocator), conditions_(allocator), copies_(allocator), loops_(allocator),
      slices_(allocator), states_(allocator), eventRuns_(allocator), failures_(allocator),
      recordedErrors_(allocator), ownMemory_(allocator) {
}

void RigProgramRunner::Clear() noexcept {
    program_ = nullptr;
    hierarchy_ = nullptr;
    inputs_.Clear();
    outputs_.Clear();
    conditions_.Clear();
    copies_.Clear();
    loops_.Clear();
    slices_.Clear();
    states_.Clear();
    historyBlocks_ = 0;
    eventRuns_.Clear();
    failures_.Clear();
    recordedErrors_.Clear();
    arrays_.Clear();
    values_.Clear();
    ownMemory_.elementTexts_.Clear();
    ownMemory_.newNameCount_ = 0;
    memory_ = &ownMemory_;
    nameBudget_ = nullptr;
}

Result<void> RigProgramRunner::Create(const RigProgram& program, RigHierarchy& hierarchy,
                                      RigNameBudget& nameBudget, Memory* memory) noexcept {
    ROCKS_ASSERT(program.IsLinked());
    Clear();
    if (auto built = Build(program); !built) {
        Clear();
        return built;
    }

    program_ = &program;
    hierarchy_ = &hierarchy;
    nameBudget_ = &nameBudget;
    memory_ = memory != nullptr ? memory : &ownMemory_;
    return Result<void>::Success();
}

Result<void> RigProgramRunner::Build(const RigProgram& program) noexcept {
    if (auto built = BuildValues(program); !built) {
        return built;
    }

    if (auto built = BuildFlow(program); !built) {
        return built;
    }

    return BuildStates(program);
}

bool RigProgramRunner::IsArrayHome(RigProgram::Home home) noexcept {
    return home == RigProgram::Home::ConstantArrays || home == RigProgram::Home::InstanceArrays;
}

const RigArray& RigProgramRunner::ArrayAt(const RigProgram::Location& location) const noexcept {
    return location.home == RigProgram::Home::ConstantArrays
               ? program_->constantArrays_[location.offset]
               : arrays_[location.offset];
}

const void* RigProgramRunner::Address(const RigProgram::Location& location) const noexcept {
    const Array<Block>& blocks =
        location.home == RigProgram::Home::Constants ? program_->constants_ : values_;
    return static_cast<const uint8*>(static_cast<const void*>(blocks.Data())) + location.offset;
}

void* RigProgramRunner::MutableAddress(const RigProgram::Location& location) noexcept {
    // 연결할 때 상수에 쓰는 것을 막았다.
    ROCKS_ASSERT(location.home == RigProgram::Home::Instance);
    return static_cast<uint8*>(static_cast<void*>(values_.Data())) + location.offset;
}

Result<void> RigProgramRunner::BuildValues(const RigProgram& program) noexcept {
    program_ = &program;
    if (auto added = values_.TryAppend(program.instanceImage_.View()); !added) {
        return added;
    }

    if (auto reserved = arrays_.TryReserve(program.instanceArrays_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::ArrayStart& start : program.instanceArrays_) {
        RigArray array(start.type, allocator_);
        if (start.constant != RigProgram::NoIndex) {
            if (auto copied = array.CopyFrom(program.constantArrays_[start.constant]); !copied) {
                return copied;
            }
        }

        (void)arrays_.TryPushBack(Move(array));
    }

    if (auto reserved = inputs_.TryReserve(program.inputs_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::Location& input : program.inputs_) {
        (void)inputs_.TryPushBack(IsArrayHome(input.home)
                                      ? RigValueView(ArrayAt(input))
                                      : RigValueView(input.type, Address(input)));
    }

    if (auto reserved = outputs_.TryReserve(program.outputs_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::Output& output : program.outputs_) {
        const RigProgram::Location& place = output.location;
        (void)outputs_.TryPushBack(IsArrayHome(place.home)
                                       ? RigValueSlot(arrays_[place.offset])
                                       : RigValueSlot(place.type, MutableAddress(place)));
    }

    return Result<void>::Success();
}

Result<void> RigProgramRunner::BuildFlow(const RigProgram& program) noexcept {
    if (auto reserved = conditions_.TryReserve(program.conditions_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::Location& condition : program.conditions_) {
        (void)conditions_.TryPushBack(Address(condition));
    }

    if (auto reserved = copies_.TryReserve(program.copies_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::Copy& source : program.copies_) {
        Copy copy;
        copy.mode = source.mode;
        copy.size = source.size;
        if (source.mode == CopyMode::Array) {
            copy.source = &ArrayAt(source.source);
            copy.target = &arrays_[source.target.offset];
        } else {
            copy.source = Address(source.source);
            copy.target = MutableAddress(source.target);
        }

        (void)copies_.TryPushBack(copy);
    }

    if (auto reserved = loops_.TryReserve(program.loops_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::Loop& source : program.loops_) {
        Loop loop;
        if (source.isArray) {
            loop.array = &ArrayAt(source.source);
            loop.elementSize = RigValueLayoutOf(source.source.type).size;
        } else {
            loop.count = static_cast<const int32*>(Address(source.source));
        }

        loop.index = source.hasIndex ? static_cast<int32*>(MutableAddress(source.index)) : nullptr;
        loop.ratio = source.hasRatio ? static_cast<double*>(MutableAddress(source.ratio)) : nullptr;
        loop.element = source.hasElement ? MutableAddress(source.element) : nullptr;
        loop.needsSlice = source.needsSlice;
        loop.needsDebugSlice = source.needsDebugSlice;
        if ((source.needsSlice || source.needsDebugSlice) && source.isNested) {
            loop.slices = static_cast<uint32>(slices_.Size());
            if (auto added = slices_.TryPushBack(SliceMap(allocator_)); !added) {
                return added;
            }
        }

        (void)loops_.TryPushBack(loop);
    }

    return Result<void>::Success();
}

Result<void> RigProgramRunner::BuildStates(const RigProgram& program) noexcept {
    if (auto reserved = states_.TryReserve(program.states_.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgram::State& source : program.states_) {
        NodeState state(allocator_);
        state.use = source.use;
        state.blockCount = static_cast<uint32>((source.size + sizeof(Block) - 1) / sizeof(Block));
        if (auto resized = state.memory.TryResize(state.blockCount); !resized) {
            return resized;
        }

        if (auto resized = state.lastRuns.TryResize(1); !resized) {
            return resized;
        }

        (void)states_.TryPushBack(Move(state));
    }

    if (auto resized = eventRuns_.TryResize(program.events_.Size()); !resized) {
        return resized;
    }

    for (uint64& run : eventRuns_) {
        run = InitialEventRun;
    }

    if (auto reserved = failures_.TryReserve(MaxFailures); !reserved) {
        return reserved;
    }

    return recordedErrors_.TryResize(program.nodes_.Size() + 1);
}

RigValueSlot RigProgramRunner::Variable(uint32 variable) noexcept {
    ROCKS_ASSERT(program_ != nullptr && variable < program_->variables_.Size());
    const RigProgram::Variable& source = program_->variables_[variable];
    if (source.isArray) {
        return RigValueSlot(arrays_[source.location]);
    }

    return RigValueSlot(source.type,
                        static_cast<uint8*>(static_cast<void*>(values_.Data())) + source.location);
}

Result<void> RigProgramRunner::ResetVariables() noexcept {
    ROCKS_ASSERT(program_ != nullptr);
    const uint8* const image =
        static_cast<const uint8*>(static_cast<const void*>(program_->instanceImage_.Data()));
    for (uint32 index = 0; index < program_->variables_.Size(); ++index) {
        const RigProgram::Variable& source = program_->variables_[index];
        const RigValueSlot slot = Variable(index);
        if (!source.isArray) {
            platform::MemoryCopy(slot.Data(), image + source.location,
                                 RigValueLayoutOf(source.type).size);
            continue;
        }

        const uint32 constant = program_->instanceArrays_[source.location].constant;
        if (auto copied = slot.CopyFrom(program_->constantArrays_[constant]); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

void RigProgramRunner::InterruptState() noexcept {
    // 회차를 하나 건너뛰면 Continuous인 상태는 모두 이어지지 않은 것이 된다.
    for (uint64& run : eventRuns_) {
        ++run;
    }
}

void RigProgramRunner::ResetState() noexcept {
    InterruptState();
    // 나머지는 실행한 적이 없는 것으로 한다. 겹친 반복의 번호도 새로 매기므로 기억도 버린다.
    for (NodeState& state : states_) {
        for (uint64& run : state.lastRuns) {
            run = state.use == RigStateUse::Continuous ? run : 0;
        }
    }

    for (SliceMap& slices : slices_) {
        slices.Clear();
    }
}

Result<void> RigProgramRunner::CopyFrom(const RigProgramRunner& source) noexcept {
    ROCKS_ASSERT(program_ != nullptr && program_ == source.program_);
    if (this == &source) {
        return Result<void>::Success();
    }

    const auto copy = [](auto& to, const auto& from) noexcept -> Result<void> {
        to.Clear();
        if (auto reserved = to.TryEnsureCapacity(from.Size()); !reserved) {
            return reserved;
        }

        return to.TryAppend(from.View());
    };

    // 표에 든 주소는 이 실행기의 메모리를 가리키므로 자리는 두고 값만 옮긴다.
    ROCKS_ASSERT(values_.Size() == source.values_.Size());
    platform::MemoryCopy(values_.Data(), source.values_.Data(), values_.Size() * sizeof(Block));
    for (usize index = 0; index < arrays_.Size(); ++index) {
        if (auto copied = arrays_[index].CopyFrom(source.arrays_[index]); !copied) {
            return copied;
        }
    }

    for (usize index = 0; index < states_.Size(); ++index) {
        if (auto copied = CopyHistories(states_[index], source.states_[index]); !copied) {
            return copied;
        }

        if (auto copied = copy(states_[index].memory, source.states_[index].memory); !copied) {
            return copied;
        }

        if (auto copied = copy(states_[index].lastRuns, source.states_[index].lastRuns); !copied) {
            return copied;
        }
    }

    for (usize index = 0; index < slices_.Size(); ++index) {
        SliceMap& slices = slices_[index];
        slices.Clear();
        if (auto reserved = slices.Reserve(source.slices_[index].Count()); !reserved) {
            return reserved;
        }

        source.slices_[index].ForEach([&](const uint64& key, const uint32& slice) noexcept {
            (void)slices.Insert(key, slice);
        });
    }

    // 이 둘의 자리는 만들 때 모두 잡았다.
    (void)copy(eventRuns_, source.eventRuns_);
    (void)copy(failures_, source.failures_);
    (void)copy(recordedErrors_, source.recordedErrors_);
    memory_->newNameCount_ = source.memory_->newNameCount_;
    return Result<void>::Success();
}

void RigProgramRunner::ClearFailures() noexcept {
    for (const RigNodeFailure& failure : failures_) {
        const usize node =
            failure.node == RigNodeFailure::NoNode ? recordedErrors_.Size() - 1 : failure.node;
        recordedErrors_[node] = 0;
    }

    failures_.Clear();
}

} // namespace rocks
