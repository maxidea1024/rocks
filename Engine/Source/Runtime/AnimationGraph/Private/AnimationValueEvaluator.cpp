#include <AnimationGraph/AnimationValueEvaluator.h>
#include <Core/Move.h>

namespace rocks {

Result<void>
AnimationValueEvaluator::Initialize(SharedPtr<const AnimationGraphData> data) noexcept {
    if (!data || !data->program) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AnimationGraphProgram& program = *data->program;
    Allocator& allocator = parameters_.GetAllocator();
    Array<AnimationValueSlot> parameters(allocator);
    Array<AnimationValueSlot> results(allocator);
    Array<uint32> stamps(allocator);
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

    data_ = Move(data);
    parameters_ = Move(parameters);
    results_ = Move(results);
    stamps_ = Move(stamps);
    inputs_ = Move(inputs);
    update_ = 1;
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

void AnimationValueEvaluator::BeginUpdate() noexcept {
    ++update_;
    if (update_ != 0) {
        return;
    }

    // 번호가 한 바퀴 돌았다. 옛 번호와 겹치지 않게 모두 지운다.
    for (uint32& stamp : stamps_) {
        stamp = 0;
    }

    update_ = 1;
}

void AnimationValueEvaluator::EvaluateInputs(const AnimationPoseNode& pose) noexcept {
    for (const uint32 command : pose.required) {
        if (stamps_[command] != update_) {
            Run(command);
        }
    }
}

void AnimationValueEvaluator::EvaluateAgain(Span<const uint32> commands) noexcept {
    for (const uint32 command : commands) {
        Run(command);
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

bool AnimationValueEvaluator::TakeInvalid() noexcept {
    const bool invalid = hasInvalid_;
    hasInvalid_ = false;
    return invalid;
}

void AnimationValueEvaluator::Run(uint32 command) noexcept {
    const AnimationValueCommand& entry = data_->program->Commands()[command];
    for (usize index = 0; index < entry.inputs.Size(); ++index) {
        inputs_[index] = Value(entry.inputs[index]);
    }

    const Span<AnimationValueSlot> outputs(results_.Data() + entry.firstResult,
                                           entry.outputs.Size());
    for (AnimationValueSlot& output : outputs) {
        output = AnimationValueSlot();
    }

    AnimationValueContext context(data_->curves.View());
    entry.evaluate(context, entry.settings,
                   Span<const AnimationValueSlot>(inputs_.Data(), entry.inputs.Size()), outputs);
    for (usize index = 0; index < outputs.Size(); ++index) {
        if (SanitizeAnimationValue(entry.outputs[index], outputs[index])) {
            context.ReportInvalid();
        }
    }

    stamps_[command] = update_;
    hasInvalid_ = hasInvalid_ || context.HasInvalid();
}

} // namespace rocks
