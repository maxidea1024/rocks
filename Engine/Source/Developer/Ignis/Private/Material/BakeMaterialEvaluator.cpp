#include "BakeMaterialEvaluator.h"

#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialOperations.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <Platform/FloatingPointEnvironment.h>

namespace rocks::bake_material_evaluator {

namespace {

using material::IrFrequency;

constexpr uint8 Unmarked = 0;
constexpr uint8 Marked = 1;
constexpr uint8 StageOperands = 0;
constexpr uint8 StageCompute = 1;
constexpr uint8 StageBranchSides = 2;
constexpr uint32 BranchCondition = 0;
constexpr uint32 BranchTrue = 1;
constexpr uint32 BranchFalse = 2;
// Visit이 처음 쌓는 뿌리 프레임 수다.
constexpr usize RootFrames = 1;

// 표본점마다 바뀌는 빈도다(칸 64개 — 14.9.2절 "묶음").
bool VariesPerLane(IrFrequency frequency) noexcept {
    return frequency == IrFrequency::Vertex || frequency == IrFrequency::Pixel;
}

} // namespace

} // namespace rocks::bake_material_evaluator

namespace rocks::bake_material {

BakeMaterialEvaluator::BakeMaterialEvaluator(Allocator& allocator) noexcept
    : roots_(allocator), reached_(allocator), computed_(allocator), slots_(allocator),
      words_(allocator), stack_(allocator) {
}

Result<void> BakeMaterialEvaluator::Prepare(const material::IrModule& module,
                                            Span<const material::IrValueId> roots) noexcept {
    namespace evaluator = bake_material_evaluator;
    prepared_ = false;
    failedValue_ = material::NoIrValue;
    values_ = module.Values();
    const usize count = values_.Size();
    roots_.Clear();
    if (auto reserved = roots_.TryReserve(roots.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = reached_.TryResize(count); !sized) {
        return sized;
    }

    for (uint8& mark : reached_) {
        mark = evaluator::Unmarked;
    }

    for (const material::IrValueId root : roots) {
        if (root >= count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)roots_.TryPushBack(root);
        reached_[root] = evaluator::Marked;
    }

    // 닿음을 피연산자로 퍼뜨린다. 피연산자는 값보다 앞 번호라(IrModule 6.6절) 뒤에서부터 한 번이다.
    // 쌓기 칸 상한: Visit은 뿌리마다 빈 쌓기 칸에서 뿌리 프레임 하나로 시작하고, 값마다 피연산자를
    // 한 번만 쌓는다(같은 값의 두 칸이 동시에 펼쳐지지 않는다 — 순환이 없다). 그래서 뿌리 프레임
    // 하나 + 닿은 값의 피연산자 수 합이다.
    usize stackLimit = evaluator::RootFrames;
    for (usize index = count; index > 0; --index) {
        const material::IrValueId id = static_cast<material::IrValueId>(index - 1);
        if (reached_[id] == evaluator::Unmarked) {
            continue;
        }

        const material::IrValue& value = values_[id];
        if (value.operandCount > material::MaxIrOperands) {
            failedValue_ = id;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 at = 0; at < value.operandCount; ++at) {
            if (value.operands[at] >= id) {
                failedValue_ = id;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            reached_[value.operands[at]] = evaluator::Marked;
        }

        stackLimit += value.operandCount;
    }

    // 칸을 잡는다. 빈도가 Vertex·Pixel이거나 넓은 피연산자를 가진 값이 넓다.
    if (auto sized = slots_.TryResize(count); !sized) {
        return sized;
    }

    usize total = 0;
    for (usize id = 0; id < count; ++id) {
        slots_[id] = BakeMaterialSlot{};
        if (reached_[id] == evaluator::Unmarked) {
            continue;
        }

        const material::IrValue& value = values_[id];
        bool wide = evaluator::VariesPerLane(value.frequency);
        for (uint32 at = 0; at < value.operandCount; ++at) {
            wide = wide || slots_[value.operands[at]].wide;
        }

        slots_[id].width = EvalWidth(value.type);
        slots_[id].wide = wide;
        total += wide ? static_cast<usize>(slots_[id].width) * BakeMaterialLanes : slots_[id].width;
    }

    if (auto sized = words_.TryResize(total); !sized) {
        return sized;
    }

    for (uint32& word : words_) {
        word = 0;
    }

    usize offset = 0;
    for (usize id = 0; id < count; ++id) {
        if (reached_[id] == evaluator::Unmarked) {
            continue;
        }

        slots_[id].words = words_.Data() + offset;
        offset += slots_[id].wide ? static_cast<usize>(slots_[id].width) * BakeMaterialLanes
                                  : slots_[id].width;
    }

    if (auto sized = computed_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = stack_.TryResize(stackLimit); !sized) {
        return sized;
    }

    prepared_ = true;
    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::Evaluate(const BakeMaterialBatch& batch,
                                             BakeMaterialInputs& inputs) noexcept {
    failedValue_ = material::NoIrValue;
    if (!prepared_ || batch.laneCount == 0 || batch.laneCount > BakeMaterialLanes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    batch_ = &batch;
    inputs_ = &inputs;
    status_ = ErrorCode::None;
    for (uint8& mark : computed_) {
        mark = bake_material_evaluator::Unmarked;
    }

    // 결정적 부동소수 환경(nearest-even, 비정규 수 보존 — 14.9.2절 "결정성", IGD50) 안에서
    // 계산한다.
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { static_cast<BakeMaterialEvaluator*>(context)->EvaluateAll(); },
        this);
    batch_ = nullptr;
    inputs_ = nullptr;
    return status_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(status_);
}

BakeMaterialSlot BakeMaterialEvaluator::Slot(material::IrValueId id) const noexcept {
    return id < slots_.Size() ? slots_[id] : BakeMaterialSlot{};
}

void BakeMaterialEvaluator::EvaluateAll() noexcept {
    for (const material::IrValueId root : roots_) {
        if (auto visited = Visit(root); !visited) {
            status_ = visited.Error();
            return;
        }
    }
}

Result<void> BakeMaterialEvaluator::Visit(material::IrValueId root) noexcept {
    namespace evaluator = bake_material_evaluator;
    usize depth = 0;
    stack_[depth++] = Frame{root, evaluator::StageOperands};
    while (depth > 0) {
        Frame& top = stack_[depth - 1];
        const material::IrValueId id = top.id;
        if (computed_[id] == evaluator::Marked) {
            --depth;
            continue;
        }

        const material::IrValue& value = values_[id];
        const bool branch = value.op == material::IrOp::Branch;
        if (top.stage == evaluator::StageOperands) {
            top.stage = evaluator::StageCompute;
            if (branch) {
                // Branch는 조건부터 계산하고 고른 쪽만 쌓는다(14.9.2절 "Branch").
                const material::IrValueId condition = value.operands[evaluator::BranchCondition];
                if (computed_[condition] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{condition, evaluator::StageOperands};
                }

                continue;
            }

            for (uint32 at = value.operandCount; at > 0; --at) {
                const material::IrValueId operand = value.operands[at - 1];
                if (computed_[operand] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{operand, evaluator::StageOperands};
                }
            }

            continue;
        }

        if (branch && top.stage == evaluator::StageCompute) {
            top.stage = evaluator::StageBranchSides;
            bool condition = false;
            const bool uniform =
                UniformCondition(value.operands[evaluator::BranchCondition], condition);
            const uint32 sides[] = {evaluator::BranchFalse, evaluator::BranchTrue};
            for (const uint32 side : sides) {
                const bool needed = !uniform || condition == (side == evaluator::BranchTrue);
                const material::IrValueId operand = value.operands[side];
                if (needed && computed_[operand] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{operand, evaluator::StageOperands};
                }
            }

            continue;
        }

        if (auto computed = Compute(id); !computed) {
            if (failedValue_ == material::NoIrValue) {
                failedValue_ = id;
            }

            return computed;
        }

        computed_[id] = evaluator::Marked;
        --depth;
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::Compute(material::IrValueId id) noexcept {
    const material::IrValue& value = values_[id];
    const BakeMaterialEvalFunction function = OperationEvalFunction(value.op);
    if (function == nullptr) {
        // 평가 함수가 아직 없는 연산(IG4a2b 몫)과 Custom 셋이다. Custom은 상태 검사가 먼저
        // 막는다(IGN005).
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    BakeMaterialEvalContext context;
    context.values = values_;
    context.slots = slots_.View();
    context.batch = batch_;
    context.inputs = inputs_;
    return function(context, value, slots_[id]);
}

bool BakeMaterialEvaluator::UniformCondition(material::IrValueId condition,
                                             bool& value) const noexcept {
    const BakeMaterialSlot& slot = slots_[condition];
    value = slot.Lane(0)[0] != 0;
    if (!slot.wide) {
        return true;
    }

    for (uint32 lane = 1; lane < batch_->laneCount; ++lane) {
        if ((slot.Lane(lane)[0] != 0) != value) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::bake_material
