#include "RigModuleRuns.h"

#include "ControlRigModuleElements.h"

#include <ControlRig/RigNameBudget.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks {

const char* DescribeRigModuleNotice(RigModuleNotice::Kind kind) noexcept {
    using Kind = RigModuleNotice::Kind;
    switch (kind) {
    case Kind::Unconnected:
        return "the module does not run: a required connector is not connected to an existing item";
    case Kind::UnconnectedLate:
        return "the module stops after the construction: a required connector is not connected to "
               "an existing item";
    case Kind::TakenName:
        return "the module does not run: the rig already has an item with this name";
    case Kind::TooManyElements:
        return "the module does not run: the rig has too many items";
    case Kind::BoneNamedLikeMesh:
        return "the bone has the name of a mesh bone but belongs to the module, so it does not "
               "move the mesh";
    }

    return "";
}

Result<void> RigModuleRuns::Create(const ControlRigData& rig, RigHierarchy& hierarchy,
                                   RigProgramRunner& base,
                                   RigProgramRunner::Memory& memory) noexcept {
    ROCKS_ASSERT(rig_ == nullptr);
    rig_ = &rig;
    hierarchy_ = &hierarchy;
    base_ = &base;
    if (auto reserved = runs_.TryReserve(rig.modules.Size()); !reserved) {
        return reserved;
    }

    for (uint32 module = 0; module < rig.modules.Size(); ++module) {
        const ControlRigModuleData& data = rig.modules[module];
        auto made = UniquePtr<Run>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        Run& run = *made.Value();
        (void)runs_.TryPushBack(Move(made.Value()));
        if (auto created =
                run.runner.Create(*data.rig->program, hierarchy, EngineRigNameBudget(), &memory);
            !created) {
            return created;
        }

        if (auto copied = run.connections.CopyFrom(data.connections); !copied) {
            return copied;
        }

        if (auto given = GiveValues(module); !given) {
            return given;
        }
    }

    return Result<void>::Success();
}

Result<void> RigModuleRuns::GiveValues(uint32 module) noexcept {
    for (const ControlRigModuleData::Value& given : rig_->modules[module].values) {
        const RigValueSlot slot = runs_[module]->runner.Variable(given.variable);
        if (!slot.IsArray()) {
            platform::MemoryCopy(slot.Data(), given.value.At(0), given.value.ByteCount());
        } else if (auto copied = slot.CopyFrom(given.value); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

bool RigModuleRuns::HasEvent(RigEvent event, Name name) const noexcept {
    for (const ControlRigModuleData& module : rig_->modules) {
        if (module.rig->program->FindEvent(event, name) != RigProgram::NoIndex) {
            return true;
        }
    }

    return false;
}

void RigModuleRuns::BeginConstruction() noexcept {
    for (const UniquePtr<Run>& run : runs_) {
        run->runner.ClearFailures();
        run->runner.ResetState();
        run->takenFailures = 0;
        run->connections.SetConstructed(false);
        run->state = State::Resting;
    }
}

uint32 RigModuleRuns::Execute(RigEvent event, Name name, const RigExecuteInput& input, uint32 count,
                              RigExecuteResult& result, uint32 only) noexcept {
    ROCKS_ASSERT(count <= runs_.Size());
    const bool isConstructing = IsConstructionEvent(event);
    // 만들기는 이벤트가 없어도 요소를 넣고 커넥터를 잇는다.
    if (!isConstructing && !HasEvent(event, name)) {
        return NoModule;
    }

    RigExecuteInput run = input;
    for (uint32 module = 0; module < count; ++module) {
        Run& entry = *runs_[module];
        bool canRun = entry.state == State::Ready;
        if (isConstructing) {
            const auto prepared = Prepare(module, event);
            if (!prepared) {
                result.isOutOfMemory = true;
                return NoModule;
            }

            canRun = prepared.Value();
        } else if (event == RigEvent::Interaction) {
            canRun = canRun && IsDragged(module, input.draggedControls);
        }

        canRun = canRun && (only == NoModule || only == module);
        // 돌지 않는 모듈의 변수에서 받는 모듈도 있다.
        if (!ReceiveVariables(module, input.maxInstructions, result)) {
            return module;
        }

        const uint32 found = canRun ? rig_->modules[module].rig->program->FindEvent(event, name)
                                    : RigProgram::NoIndex;
        if (found != RigProgram::NoIndex) {
            run.module = module;
            run.connections = &entry.connections;
            run.maxInstructions = input.maxInstructions - result.instructionCount;
            result.Add(entry.runner.Execute(found, run));
            if (!result.isComplete) {
                return module;
            }
        }

        // 만들기는 메모리가 모자라면 처음부터 다시 한다.
        if (isConstructing && result.isOutOfMemory) {
            return NoModule;
        }
    }

    return NoModule;
}

uint32 RigModuleRuns::Connect(uint32 module, RigEvent constructing, const RigExecuteInput& input,
                              RigExecuteResult& result) noexcept {
    Run& entry = *runs_[module];
    entry.connections.SetConstructed(constructing == RigEvent::PostConstruction);
    entry.connections.Refresh(*hierarchy_);
    if (!ReceiveVariables(module, input.maxInstructions, result)) {
        return module;
    }

    const uint32 found = rig_->modules[module].rig->program->FindEvent(RigEvent::Connect, Name());
    if (found == RigProgram::NoIndex) {
        return NoModule;
    }

    RigExecuteInput run = input;
    run.module = module;
    run.connections = &entry.connections;
    run.maxInstructions = input.maxInstructions - result.instructionCount;
    result.Add(entry.runner.Execute(found, run));
    return result.isComplete ? uint32(NoModule) : module;
}

Result<bool> RigModuleRuns::Prepare(uint32 module, RigEvent event) noexcept {
    Run& run = *runs_[module];
    if (event == RigEvent::PostConstruction) {
        run.connections.SetConstructed(true);
        run.connections.Refresh(*hierarchy_);
        if (run.state == State::Built && IsConnected(module, true)) {
            run.state = State::Ready;
        }

        return Result<bool>::Success(run.state == State::Ready);
    }

    run.connections.Refresh(*hierarchy_);
    if (!IsConnected(module, false) || !HasRoom(module)) {
        return Result<bool>::Success(false);
    }

    const auto added =
        AddModuleElements(rig_->modules[module], module, run.connections, *hierarchy_);
    if (!added) {
        // 나머지는 모듈 rig를 읽을 때와 HasRoom이 걸렀다.
        ROCKS_ASSERT(added.Error() == ErrorCode::OutOfMemory);
        return Result<bool>::Failure(added.Error());
    }

    run.state = State::Built;
    return Result<bool>::Success(true);
}

bool RigModuleRuns::IsConnected(uint32 module, bool isAfterConstruction) noexcept {
    using Kind = RigModuleNotice::Kind;
    bool isConnected = true;
    for (const ControlRigModuleRig::Connector& connector : rig_->modules[module].rig->connectors) {
        if (connector.isOptional || connector.isAfterConstruction != isAfterConstruction ||
            IsRigConnected(*hierarchy_, runs_[module]->connections, connector.name)) {
            continue;
        }

        isConnected = false;
        Note({isAfterConstruction ? Kind::UnconnectedLate : Kind::Unconnected, module,
              RigElementKey{RigElementKind::Connector, connector.name}});
    }

    return isConnected;
}

bool RigModuleRuns::HasRoom(uint32 module) noexcept {
    const ControlRigModuleData& data = rig_->modules[module];
    const Span<const ControlRigModuleRig::Dependent> dependents = data.rig->dependents.View();
    // 잇지 않은 선택 커넥터에 딸린 요소는 넣지 않는다.
    const auto isSkipped = [&](const ControlRigModuleRig::Dependent& dependent) noexcept {
        return !IsRigConnected(*hierarchy_, runs_[module]->connections,
                               data.rig->connectors[dependent.connector].name);
    };
    const auto isLeftOut = [&](uint32 element) noexcept {
        for (const ControlRigModuleRig::Dependent& dependent : dependents) {
            if (dependent.element == element && isSkipped(dependent)) {
                return true;
            }
        }

        return false;
    };
    const usize room = RigHierarchy::MaxElements - hierarchy_->ElementCount();
    usize count = data.elementNames.Size();
    // 거의 찬 rig에서만 하나씩 본다.
    for (uint32 element = 0; count > room && element < data.elementNames.Size(); ++element) {
        count -= isLeftOut(element) ? 1 : 0;
    }

    if (count > room) {
        Note({RigModuleNotice::Kind::TooManyElements, module, RigElementKey()});
        return false;
    }

    // 메시의 본이 이 이름일 수 있다. 읽을 때는 메시를 모른다.
    for (uint32 element = 0; element < data.elementNames.Size(); ++element) {
        const RigElementKey key{data.rig->elements[element].kind, data.elementNames[element]};
        if (hierarchy_->Find(key) != RigHierarchy::NoElement && !isLeftOut(element)) {
            Note({RigModuleNotice::Kind::TakenName, module, key});
            return false;
        }
    }

    return true;
}

bool RigModuleRuns::IsDragged(uint32 module, Span<const Name> controls) const noexcept {
    for (const Name control : controls) {
        const uint32 element = hierarchy_->Find(RigElementKey{RigElementKind::Control, control});
        if (element != RigHierarchy::NoElement && hierarchy_->ModuleOf(element) == module) {
            return true;
        }
    }

    return false;
}

bool RigModuleRuns::ReceiveVariables(uint32 module, uint64 maxInstructions,
                                     RigExecuteResult& result) noexcept {
    RigExecuteInput input;
    input.module = module;
    for (const ControlRigModuleData::Binding& binding : rig_->modules[module].bindings) {
        const bool isOwn = binding.sourceModule == NoModule;
        const RigProgramRunner::VariableSource source{
            .runner = isOwn ? *base_ : runs_[binding.sourceModule]->runner,
            .variable = binding.sourceVariable,
            .module = binding.sourceModule,
            .connections = isOwn ? nullptr : &runs_[binding.sourceModule]->connections};
        input.maxInstructions = maxInstructions - result.instructionCount;
        result.Add(runs_[module]->runner.ReceiveVariable(binding.variable, source, input));
        if (!result.isComplete) {
            return false;
        }
    }

    return true;
}

void RigModuleRuns::EndConstruction(const ControlRigBones* bones) noexcept {
    for (const UniquePtr<Run>& run : runs_) {
        run->connections.Refresh(*hierarchy_);
        run->runner.ResetState();
    }

    if (runs_.IsEmpty() || bones == nullptr) {
        return;
    }

    for (uint32 element = 0; element < hierarchy_->ElementCount(); ++element) {
        const uint32 module = hierarchy_->ModuleOf(element);
        if (module != NoModule && hierarchy_->Kind(element) == RigElementKind::Bone &&
            bones->Find(hierarchy_->ShortName(element)) != ControlRigBones::NoBone) {
            Note({RigModuleNotice::Kind::BoneNamedLikeMesh, module, hierarchy_->Key(element)});
        }
    }
}

void RigModuleRuns::Note(const RigModuleNotice& notice) noexcept {
    for (const RigModuleNotice& known : notices_) {
        if (known == notice) {
            return;
        }
    }

    // 적지 못하면 다음에 만들 때 다시 적는다.
    (void)notices_.TryPushBack(notice);
}

void RigModuleRuns::InterruptState() noexcept {
    for (const UniquePtr<Run>& run : runs_) {
        run->runner.InterruptState();
    }
}

void RigModuleRuns::ResetState() noexcept {
    for (const UniquePtr<Run>& run : runs_) {
        run->runner.ResetState();
    }
}

Result<void> RigModuleRuns::ResetVariables() noexcept {
    for (uint32 module = 0; module < runs_.Size(); ++module) {
        if (auto reset = runs_[module]->runner.ResetVariables(); !reset) {
            return reset;
        }

        if (auto given = GiveValues(module); !given) {
            return given;
        }
    }

    return Result<void>::Success();
}

Result<void> RigModuleRuns::CopyFrom(const RigModuleRuns& source) noexcept {
    ROCKS_ASSERT(rig_ == source.rig_);
    for (uint32 module = 0; module < runs_.Size(); ++module) {
        Run& run = *runs_[module];
        const Run& from = *source.runs_[module];
        if (auto copied = run.runner.CopyFrom(from.runner); !copied) {
            return copied;
        }

        if (auto copied = run.connections.CopyFrom(from.connections); !copied) {
            return copied;
        }

        run.takenFailures = from.takenFailures;
        run.state = from.state;
    }

    notices_.Clear();
    return notices_.TryAppend(source.notices_.View());
}

Span<const RigNodeFailure> RigModuleRuns::TakeFailures(uint32 module) noexcept {
    Run& run = *runs_[module];
    const Span<const RigNodeFailure> failures = run.runner.Failures();
    const usize taken = run.takenFailures;
    run.takenFailures = failures.Size();
    return failures.Slice(taken, failures.Size() - taken);
}

} // namespace rocks
