#include <AnimationGraph/AnimationValueContext.h>
#include <AnimationGraph/AnimationValueEvaluator.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

float AnimationValueContext::PoseCurve(Name name) const noexcept {
    return frame_.poseCurves != nullptr ? frame_.poseCurves->Get(name) : 0.0f;
}

Result<void>
AnimationValueEvaluator::Initialize(SharedPtr<const AnimationGraphData> data) noexcept {
    if (!data || !data->program) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AnimationGraphProgram& program = *data->program;
    Allocator& allocator = parameters_.GetAllocator();
    Array<AnimationValueSlot> parameters(allocator);
    Array<AnimationValueSlot> results(allocator);
    Array<uint64> stamps(allocator);
    Array<AnimationValueSlot> inputs(allocator);
    if (auto copied = parameters.TryAppend(program.ParameterDefaults()); !copied) {
        return copied;
    }

    if (auto sized = results.TryResize(program.ResultCount()); !sized) {
        return sized;
    }

    if (auto sized = stamps.TryResize(program.Commands().Size()); !sized) {
        return sized;
    }

    if (auto sized = inputs.TryResize(program.MaxCommandInputs()); !sized) {
        return sized;
    }

    if (auto allocated = states_.Allocate(program.ValueStateLayout()); !allocated) {
        return allocated;
    }

    data_ = Move(data);
    parameters_ = Move(parameters);
    results_ = Move(results);
    stamps_ = Move(stamps);
    inputs_ = Move(inputs);
    update_ = AnimationValueUpdate();
    update_.update = 0;
    hasInvalid_ = false;
    return Result<void>::Success();
}

Result<void>
AnimationValueEvaluator::SetParameters(Span<const AnimationValueSlot> values) noexcept {
    if (values.Size() != parameters_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < values.Size(); ++index) {
        parameters_[index] = values[index];
    }

    return Result<void>::Success();
}

void AnimationValueEvaluator::BeginUpdate(const AnimationValueUpdate& update) noexcept {
    ROCKS_ASSERT(update.update > update_.update && update.update > update.lastUpdate);
    update_ = update;
}

void AnimationValueEvaluator::Reset() noexcept {
    for (uint64& stamp : stamps_) {
        stamp = 0;
    }

    states_.Clear();
}

void AnimationValueEvaluator::EvaluateInputs(const AnimationPoseNode& pose) noexcept {
    for (const uint32 command : pose.required) {
        if (stamps_[command] != update_.update) {
            Run(command, pose.machine, pose.transition);
        }
    }
}

void AnimationValueEvaluator::EvaluateAgain(Span<const uint32> commands, uint32 machine) noexcept {
    for (const uint32 command : commands) {
        Run(command, machine, NoAnimationTransition);
    }
}

AnimationValueSlot AnimationValueEvaluator::Value(AnimationValueRef ref) const noexcept {
    switch (ref.Table()) {
    case AnimationValueTable::Parameter:
        return parameters_[ref.Index()];
    case AnimationValueTable::Constant:
        return data_->program->Constants()[ref.Index()];
    case AnimationValueTable::Result:
        return results_[ref.Index()];
    }

    return AnimationValueSlot();
}

Optional<AnimationValueSlot> AnimationValueEvaluator::ValueAt(AnimationValueRef ref,
                                                              uint64 update) const noexcept {
    using Found = Optional<AnimationValueSlot>;
    switch (ref.Table()) {
    case AnimationValueTable::Parameter:
        return ref.Index() < parameters_.Size() ? Found(Value(ref)) : Found();
    case AnimationValueTable::Constant:
        return ref.Index() < data_->program->Constants().Size() ? Found(Value(ref)) : Found();
    case AnimationValueTable::Result:
        break;
    default:
        return Found();
    }

    if (ref.Index() >= results_.Size()) {
        return Found();
    }

    // 결과의 자리는 명령의 순서다. 자리를 넘지 않는 마지막 명령이 그 결과를 낸다.
    const Span<const AnimationValueCommand> commands = data_->program->Commands();
    usize first = 0;
    usize last = commands.Size();
    while (last - first > 1) {
        const usize middle = first + (last - first) / 2;
        if (commands[middle].firstResult <= ref.Index()) {
            first = middle;
        } else {
            last = middle;
        }
    }

    return stamps_[first] == update ? Found(Value(ref)) : Found();
}

bool AnimationValueEvaluator::TakeInvalid() noexcept {
    const bool invalid = hasInvalid_;
    hasInvalid_ = false;
    return invalid;
}

void AnimationValueEvaluator::Run(uint32 command, uint32 machine, uint32 transition) noexcept {
    const AnimationValueCommand& entry = data_->program->Commands()[command];
    for (usize index = 0; index < entry.inputs.Size(); ++index) {
        inputs_[index] = Value(entry.inputs[index]);
    }

    const Span<AnimationValueSlot> outputs(results_.Data() + entry.firstResult,
                                           entry.outputs.Size());
    for (AnimationValueSlot& output : outputs) {
        output = AnimationValueSlot();
    }

    AnimationValueFrame frame;
    frame.curves = data_->curves.View();
    frame.poseCurves = update_.poseCurves;
    frame.unit = update_.unit;
    frame.machine = machine;
    frame.transition = transition;
    frame.deltaSeconds = update_.deltaSeconds;
    frame.restarted = stamps_[command] == 0 || stamps_[command] < update_.lastUpdate;
    if (entry.hasState) {
        frame.state = states_.At(entry.stateOffset);
    }

    AnimationValueContext context(frame);
    entry.evaluate(context, entry.settings,
                   Span<const AnimationValueSlot>(inputs_.Data(), entry.inputs.Size()), outputs);
    for (usize index = 0; index < outputs.Size(); ++index) {
        if (SanitizeAnimationValue(entry.outputs[index], outputs[index])) {
            context.ReportInvalid();
        }
    }

    stamps_[command] = update_.update;
    hasInvalid_ = hasInvalid_ || context.HasInvalid();
}

} // namespace rocks
