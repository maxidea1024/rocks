#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 차례 번호를 줄 수 없을 때의 값이다. 상태를 고르는 쪽이 오류로 바꾼다.
constexpr uint32 SliceLimit = NumericLimits<uint32>::Max();
constexpr uint32 SliceOutOfMemory = SliceLimit - 1;

// 배열의 복사는 이만큼마다 명령 하나로 센다. 큰 배열을 반복에서 옮겨도 명령의 한도가 막는다.
constexpr usize ArrayBytesPerInstruction = 64;

// 계층이 훑은 요소와 부모를 이만큼마다 명령 하나로 센다. 하나씩 세면 뼈가 많은 정상적인 rig가
// 한도에 걸리고, 세지 않으면 긴 사슬을 반복 안에서 움직이는 rig가 편집기를 멈춘다.
constexpr uint64 VisitsPerInstruction = 32;

constexpr uint32 ErrorBit(RigNodeError error) noexcept {
    return 1u << static_cast<uint32>(error);
}

// 바깥의 수에 안쪽의 차례를 섞는다(splitmix64의 마무리). 앞에 돈 횟수와 상관없이 같은 짝이면 같다.
constexpr uint64 NestedKey(uint64 outer, uint32 iteration) noexcept {
    uint64 mixed = (outer + 1) * 0x9e3779b97f4a7c15ull;
    mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ull;
    mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebull;
    return (mixed ^ (mixed >> 31)) + iteration;
}

template <typename T>
const T& Read(const void* data) noexcept {
    return *static_cast<const T*>(data);
}

template <typename T>
void Write(void* data, const T& value) noexcept {
    *static_cast<T*>(data) = value;
}

} // namespace

RigExecuteResult RigProgramRunner::Execute(uint32 event, const RigExecuteInput& input) noexcept {
    ROCKS_ASSERT(program_ != nullptr && event < program_->events_.Size());
    ROCKS_ASSERT(math::IsFinite(input.deltaSeconds) && input.deltaSeconds >= 0.0);
    ROCKS_ASSERT(math::IsFinite(input.worldSeconds) && input.rigToWorld.IsValid());
    module_ = input.module;
    RigExecutionContext context(*hierarchy_);
    context.event_ = program_->events_[event].event;
    context.deltaSeconds_ = input.deltaSeconds;
    context.worldSeconds_ = input.worldSeconds;
    context.debug_ = input.debug;
    context.bones_ = input.bones;
    context.collision_ = input.collision;
    context.attributes_ = input.attributes;
    context.module_ = input.module;
    context.connections_ = input.connections;
    context.candidates_ = input.candidates;
    context.rigToWorld_ = input.rigToWorld;
    context.runner_ = this;
    context.remaining_ = input.maxInstructions;
    context.countedVisits_ = context.hierarchy_->VisitedCount();
    if (context.IsConstructing()) {
        memory_->newNameCount_ = 0;
    }

    Run run{context, RigExecuteResult()};
    run.result.isComplete = RunEvent(event, run);
    run.result.instructionCount = input.maxInstructions - context.remaining_;
    return run.result;
}

void* RigProgramRunner::ScratchMemory(usize bytes) noexcept {
    const usize blocks = (bytes - 1) / sizeof(Block) + 1;
    Array<Block>& scratch = memory_->scratch_;
    if (blocks > scratch.Size() &&
        (!scratch.TryEnsureCapacity(blocks) || !scratch.TryResize(blocks))) {
        return nullptr;
    }

    return scratch.Data();
}

bool RigProgramRunner::RunEvent(uint32 index, Run& run) noexcept {
    const RigProgram::Event& event = program_->events_[index];
    const uint64 eventRun = ++eventRuns_[index];
    if (!run.context.Spend(event.endInstruction - event.firstInstruction)) {
        return false;
    }

    // 연결할 때 깊이와 모든 번호를 확인했으므로 여기서는 보지 않는다.
    Frame frames[RigProgramLimits::LoopDepth];
    uint32 depth = 0;
    const RigInstruction* const instructions = program_->instructions_.Data();
    uint32 next = event.firstInstruction;
    for (;;) {
        const RigInstruction& instruction = instructions[next];
        ++next;
        switch (instruction.opcode) {
        case RigOpcode::End:
            return true;
        case RigOpcode::Call:
            if (!CallNode(instruction.first, depth == 0 ? nullptr : &frames[depth - 1], eventRun,
                          run)) {
                return false;
            }

            break;
        case RigOpcode::Copy:
            if (!RunCopy(copies_[instruction.first], run)) {
                return false;
            }

            break;
        case RigOpcode::Jump:
            next = instruction.first;
            break;
        case RigOpcode::JumpIfFalse:
            next = Read<bool>(conditions_[instruction.second]) ? next : instruction.first;
            break;
        case RigOpcode::JumpTable:
            next = FindJump(instruction, next);
            break;
        case RigOpcode::LoopBegin: {
            const Loop& loop = loops_[instruction.first];
            const int32 count =
                loop.array != nullptr ? static_cast<int32>(loop.array->Count()) : *loop.count;
            if (count <= 0) {
                next = instruction.second + 1;
                break;
            }

            Frame& frame = frames[depth];
            frame = Frame{&loop, next - 1, instruction.second, 0, static_cast<uint32>(count)};
            if (!StartIteration(frame, depth == 0 ? nullptr : &frames[depth - 1], run)) {
                return false;
            }

            ++depth;
            break;
        }
        case RigOpcode::LoopEnd:
        case RigOpcode::LoopContinue: {
            Frame& frame = frames[depth - 1];
            ++frame.iteration;
            // 도는 동안 배열이 줄었으면 없는 원소를 읽지 않고 끝낸다.
            const RigArray* const array = frame.loop->array;
            if (frame.iteration >= frame.count ||
                (array != nullptr && frame.iteration >= array->Count())) {
                next = frame.end + 1;
                --depth;
                break;
            }

            next = frame.begin + 1;
            if (!StartIteration(frame, depth == 1 ? nullptr : &frames[depth - 2], run)) {
                return false;
            }

            break;
        }
        case RigOpcode::LoopExit:
            next = frames[depth - 1].end + 1;
            --depth;
            break;
        case RigOpcode::CallEvent:
            if (!RunEvent(instruction.first, run)) {
                return false;
            }

            break;
        }
    }
}

bool RigProgramRunner::StartIteration(Frame& frame, const Frame* outer, Run& run) noexcept {
    if (!run.context.Spend(frame.end - frame.begin)) {
        return false;
    }

    const Loop& loop = *frame.loop;
    if (loop.index != nullptr) {
        *loop.index = static_cast<int32>(frame.iteration);
    }

    if (loop.ratio != nullptr) {
        *loop.ratio = frame.count <= 1 ? 0.0
                                       : static_cast<double>(frame.iteration) /
                                             static_cast<double>(frame.count - 1);
    }

    if (loop.element != nullptr) {
        platform::MemoryCopy(loop.element, loop.array->At(frame.iteration), loop.elementSize);
    }

    if (loop.needsSlice || (loop.needsDebugSlice && run.context.Debug() != nullptr)) {
        frame.key = outer == nullptr ? frame.iteration : NestedKey(outer->key, frame.iteration);
        frame.slice = loop.slices == RigProgram::NoIndex
                          ? frame.iteration
                          : NestedSlice(slices_[loop.slices], outer->slice, frame.iteration);
    }

    return true;
}

uint32 RigProgramRunner::NestedSlice(SliceMap& slices, uint32 outer, uint32 iteration) noexcept {
    if (outer >= MaxStatesPerNode) {
        return outer == SliceOutOfMemory ? SliceOutOfMemory : SliceLimit;
    }

    const uint64 key = (static_cast<uint64>(outer) << 32) | iteration;
    if (const uint32* const found = slices.Find(key)) {
        return *found;
    }

    const uint32 slice = static_cast<uint32>(slices.Count());
    if (slice >= MaxStatesPerNode) {
        return SliceLimit;
    }

    return slices.Insert(key, slice) ? slice : SliceOutOfMemory;
}

bool RigProgramRunner::SelectState(uint32 index, uint32 slice, uint64 eventRun,
                                   RigExecutionContext& context) noexcept {
    NodeState& state = states_[index];
    const bool isCache = state.use == RigStateUse::Cache;
    context.stateSize_ = program_->states_[index].size;
    // 기억을 얻지 못한 노드는 늘 처음 도는 것과 같다.
    context.isFirstRun_ = true;
    if (slice >= MaxStatesPerNode) {
        if (isCache) {
            return true;
        }

        context.Fail(slice == SliceOutOfMemory ? RigNodeError::OutOfMemory
                                               : RigNodeError::LimitExceeded);
        return false;
    }

    if (slice >= state.lastRuns.Size()) {
        const usize count = static_cast<usize>(slice) + 1;
        const usize blockCount = count * state.blockCount;
        // 회차의 표를 마지막에 늘린다. 상태의 수는 그 표가 정한다.
        if (!state.memory.TryEnsureCapacity(blockCount) || !state.memory.TryResize(blockCount) ||
            !state.lastRuns.TryEnsureCapacity(count) || !state.lastRuns.TryResize(count)) {
            if (isCache) {
                return true;
            }

            context.Fail(RigNodeError::OutOfMemory);
            return false;
        }
    }

    Block* const memory = state.memory.Data() + static_cast<usize>(slice) * state.blockCount;
    uint64& lastRun = state.lastRuns[slice];
    context.isFirstRun_ =
        state.use == RigStateUse::Continuous ? lastRun + 1 != eventRun : lastRun == 0;
    if (context.isFirstRun_) {
        platform::MemoryZero(memory, static_cast<usize>(state.blockCount) * sizeof(Block));
        if (slice < state.histories.Size()) {
            state.histories[slice].bytes = 0;
        }
    }

    lastRun = eventRun;
    context.state_ = memory;
    return true;
}

bool RigProgramRunner::CallNode(uint32 index, const Frame* frame, uint64 eventRun,
                                Run& run) noexcept {
    const uint32 slice = frame != nullptr ? frame->slice : 0;
    const RigProgram::Node& node = program_->nodes_[index];
    const Span<const RigValueView> inputs(inputs_.Data() + node.firstInput, node.inputCount);
    const Span<const RigValueSlot> outputs(outputs_.Data() + node.firstOutput, node.outputCount);
    for (uint32 output = 0; output < node.outputCount; ++output) {
        if (!program_->outputs_[node.firstOutput + output].isReset) {
            continue;
        }

        const RigValueSlot& slot = outputs[output];
        if (slot.IsArray()) {
            slot.Clear();
        } else {
            FillRigValueDefaults(slot.Type(), slot.Data(), 1);
        }
    }

    RigExecutionContext& context = run.context;
    context.errors_ = 0;
    context.state_ = nullptr;
    context.stateSize_ = 0;
    context.node_ = index;
    context.iteration_ = slice;
    context.iterationKey_ = frame != nullptr ? frame->key : 0;
    context.isFirstRun_ = false;
    if (node.state == RigProgram::NoIndex || SelectState(node.state, slice, eventRun, context)) {
        const RigNodeType& type = node.registered.type;
        if (type.kind == RigNodeKind::Pure) {
            type.evaluate(context, node.settings, inputs, outputs);
        } else {
            type.execute(context, node.settings, inputs, outputs);
        }
    }

    if (context.errors_ != 0) {
        Record(index, context.errors_, run.result, context.failedElements_);
    }

    // 노드 하나가 계층을 얼마나 훑을지는 부르기 전에 알 수 없다. 나머지는 다음 노드로 넘긴다.
    const uint64 instructions =
        (context.hierarchy_->VisitedCount() - context.countedVisits_) / VisitsPerInstruction;
    context.countedVisits_ += instructions * VisitsPerInstruction;
    (void)context.Spend(instructions);
    return !context.isOutOfInstructions_;
}

bool RigProgramRunner::RunCopy(const Copy& copy, Run& run) noexcept {
    switch (copy.mode) {
    case CopyMode::Bytes:
        // 같은 값의 다른 성분이나 같은 자리로도 옮긴다.
        platform::MemoryMove(copy.target, copy.source, copy.size);
        break;
    case CopyMode::Array: {
        const RigArray& source = Read<RigArray>(copy.source);
        if (!run.context.Spend(source.ByteCount() / ArrayBytesPerInstruction)) {
            return false;
        }

        if (!static_cast<RigArray*>(copy.target)->CopyFrom(source)) {
            Record(RigNodeFailure::NoNode, ErrorBit(RigNodeError::OutOfMemory), run.result);
        }

        break;
    }
    case CopyMode::BoolToInt:
        Write<int32>(copy.target, Read<bool>(copy.source) ? 1 : 0);
        break;
    case CopyMode::BoolToFloat:
        Write<double>(copy.target, Read<bool>(copy.source) ? 1.0 : 0.0);
        break;
    case CopyMode::BoolToSingle:
        Write<float>(copy.target, Read<bool>(copy.source) ? 1.0f : 0.0f);
        break;
    case CopyMode::IntToFloat:
        Write<double>(copy.target, static_cast<double>(Read<int32>(copy.source)));
        break;
    case CopyMode::IntToSingle:
        Write<float>(copy.target, static_cast<float>(Read<int32>(copy.source)));
        break;
    case CopyMode::SingleToDouble:
        Write<double>(copy.target, static_cast<double>(Read<float>(copy.source)));
        break;
    case CopyMode::DoubleToSingle: {
        const double value = Read<double>(copy.source);
        const bool fits = math::Abs(value) <= static_cast<double>(NumericLimits<float>::Max());
        Write<float>(copy.target, fits ? static_cast<float>(value) : 0.0f);
        if (!fits) {
            Record(RigNodeFailure::NoNode, ErrorBit(RigNodeError::NotFinite), run.result);
        }

        break;
    }
    case CopyMode::QuaternionToRotator: {
        auto angles = Rotator<double>::TryFromQuaternion(Read<Quatd>(copy.source));
        Write<Rotator<double>>(copy.target, angles ? angles.Value() : Rotator<double>());
        if (!angles) {
            Record(RigNodeFailure::NoNode, ErrorBit(RigNodeError::NotFinite), run.result);
        }

        break;
    }
    case CopyMode::RotatorToQuaternion:
        Write<Quatd>(copy.target, Read<Rotator<double>>(copy.source).ToQuaternion());
        break;
    }

    return true;
}

uint32 RigProgramRunner::FindJump(const RigInstruction& instruction, uint32 next) const noexcept {
    const int32 value = Read<int32>(conditions_[instruction.first]);
    uint32 begin = instruction.second;
    uint32 end = begin + instruction.third;
    while (begin < end) {
        const uint32 middle = begin + (end - begin) / 2;
        const RigProgramJump& jump = program_->jumps_[middle];
        if (jump.value == value) {
            return jump.target;
        }

        if (jump.value < value) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return next;
}

void RigProgramRunner::Record(uint32 node, uint32 errors, RigExecuteResult& result,
                              Span<const RigElementKey> elements) noexcept {
    uint16& recorded =
        recordedErrors_[node == RigNodeFailure::NoNode ? recordedErrors_.Size() - 1 : node];
    for (uint32 error = 0; error < RigNodeErrorCount; ++error) {
        const uint32 bit = 1u << error;
        if ((errors & bit) == 0) {
            continue;
        }

        const RigNodeFailure failure{node, static_cast<RigNodeError>(error),
                                     elements.IsEmpty() ? RigElementKey() : elements[error],
                                     module_};
        result.isOutOfMemory = result.isOutOfMemory || failure.error == RigNodeError::OutOfMemory;
        if (result.failureCount++ == 0) {
            result.firstFailure = failure;
        }

        // 목록이 차면 적지 않은 것으로 남긴다. ClearFailures 뒤에 다시 적힌다.
        if ((recorded & bit) == 0 && failures_.Size() < MaxFailures) {
            recorded = static_cast<uint16>(recorded | bit);
            (void)failures_.TryPushBack(failure);
        }
    }
}

} // namespace rocks
