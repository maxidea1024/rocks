#include <Base/Compiler.h>
#include <ControlRig/ControlRig.h>

#include "ControlRigLog.h"

#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigModules.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <ControlRig/RigProgramFile.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

ControlRig::ControlRig(Allocator& allocator) noexcept
    : elements(allocator), controls(allocator), connectors(allocator), modules(allocator),
#if ROCKS_WITH_EDITOR_DATA
      variables(allocator), document(allocator), layout(allocator), previewMesh(allocator),
      skeletonSource(allocator),
#endif
      program(allocator) {
}

namespace {

void LogProblem(const ControlRig& rig, const ControlRigProblem& problem, NamePool& names) noexcept {
    Name name;
    if (problem.element != ControlRigProblem::None) {
        name = rig.elements[problem.element].name;
    } else if (problem.control != ControlRigProblem::None) {
        name = rig.controls[problem.control].name;
    } else if (problem.connector != ControlRigProblem::None) {
        name = rig.connectors[problem.connector].name;
    }

    auto lease = names.Acquire(name);
    Log::Error(LogControlRig, "Control rig {Asset}: {Problem} (element \"{Element}\")", rig.Id(),
               DescribeControlRigProblem(problem.kind),
               lease ? lease.Value().View() : StringView());
}

void LogModuleProblem(const ControlRig& rig, const ControlRigModuleRigs& modules,
                      const ControlRigModuleProblem& problem, NamePool& names) noexcept {
    const Name module = problem.module != ControlRigModuleProblem::None
                            ? modules.Views()[problem.module].name
                            : Name();
    auto moduleText = names.Acquire(module);
    auto text = names.Acquire(problem.name);
    Log::Write(problem.IsError() ? LogLevel::Error : LogLevel::Warning, LogControlRig,
               RuntimeTemplate("Control rig {Asset}: {Problem} (module \"{Module}\", \"{Name}\")"),
               rig.Id(), DescribeControlRigModuleProblem(problem.kind),
               moduleText ? moduleText.Value().View() : StringView(),
               text ? text.Value().View() : StringView());
}

Result<void> ReadModules(const ControlRig& rig, const ControlRigModuleRigs& modules,
                         NamePool& names, const RigNodeRegistry& nodes, ControlRigData& data,
                         Array<ControlRigModuleProblem>* reported) noexcept {
    Allocator& allocator = data.hierarchy.GetAllocator();
    Array<ControlRigModuleRig::Variable> variables(allocator);
    for (uint32 index = 0; index < data.VariableCount(); ++index) {
        if (auto pushed = variables.TryPushBack(data.Variable(index)); !pushed) {
            return pushed;
        }
    }

    Array<ControlRigModuleProblem> logged(allocator);
    Array<ControlRigModuleProblem>& problems = reported != nullptr ? *reported : logged;
    auto read = ReadControlRigModules(
        {rig, modules, data.hierarchy, variables.View(), names, &nodes}, data.modules, problems);
    for (const ControlRigModuleProblem& problem : logged) {
        LogModuleProblem(rig, modules, problem, names);
    }

    if (!read) {
        return read;
    }

    // 모듈의 번호는 목록의 차례와 같다. 이름은 앞에서 검사했다.
    RigHierarchyBuilder builder(data.hierarchy);
    for (const ControlRigModuleData& module : data.modules) {
        if (auto added = builder.AddModule(module.name, module.parent); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return read;
}

// 혼자 돌릴 때의 이음이다.
Result<void> ReadPreview(const ControlRig& rig, RigConnections& out) noexcept {
    Array<RigElementKey> keys(rig.connectors.GetAllocator());
    for (const ControlRigConnector& connector : rig.connectors) {
        if (connector.previewTargets.IsEmpty()) {
            continue;
        }

        keys.Clear();
        for (const ControlRigTarget& target : connector.previewTargets) {
            if (auto pushed = keys.TryPushBack(target.Key()); !pushed) {
                return pushed;
            }
        }

        if (auto added = out.Add(connector.name, keys.View(), connector.isAfterConstruction);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

uint32 ControlRigData::VariableCount() const noexcept {
    if (!modules.IsEmpty()) {
        const ControlRigModuleData& last = modules[modules.Size() - 1];
        return last.firstVariable + static_cast<uint32>(last.rig->variables.Size());
    }

    return static_cast<uint32>(program->Variables().Size());
}

ControlRigModuleRig::Variable ControlRigData::Variable(uint32 variable) const noexcept {
    const Span<const RigProgram::Variable> own = program->Variables();
    if (variable < own.Size()) {
        const RigProgram::Variable& found = own[variable];
        return {found.name, found.type, found.isArray, found.isPublic, Name()};
    }

    const uint32 module = ModuleOfVariable(variable);
    const uint32 index = variable - modules[module].firstVariable;
    ControlRigModuleRig::Variable found = modules[module].rig->variables[index];
    found.name = modules[module].variableNames[index];
    return found;
}

uint32 ControlRigData::ModuleOfVariable(uint32 variable) const noexcept {
    ROCKS_ASSERT(variable < VariableCount());
    if (variable < program->Variables().Size()) {
        return RigHierarchy::NoModule;
    }

    // 변수가 없는 모듈은 다음 모듈과 첫 번호가 같다. 뒤에서부터 보면 가진 모듈이 먼저 나온다.
    uint32 module = static_cast<uint32>(modules.Size()) - 1;
    while (modules[module].firstVariable > variable || modules[module].rig->variables.IsEmpty()) {
        --module;
    }

    return module;
}

bool ControlRigData::ReceivesValue(uint32 variable) const noexcept {
    const uint32 module = ModuleOfVariable(variable);
    if (module == RigHierarchy::NoModule) {
        return false;
    }

    for (const ControlRigModuleData::Binding& binding : modules[module].bindings) {
        if (modules[module].firstVariable + binding.variable == variable) {
            return true;
        }
    }

    return false;
}

bool ControlRigData::IsSettable(uint32 variable) const noexcept {
    return Variable(variable).isPublic && !ReceivesValue(variable);
}

namespace {

bool HasNamedEvent(const RigProgram& program, Name event) noexcept {
    return program.FindEvent(RigEvent::Named, event) != RigProgram::NoIndex;
}

} // namespace

ControlRigEventTarget ControlRigData::FindEvent(Name name) const noexcept {
    bool isFound = HasNamedEvent(*program, name);
    for (const ControlRigModuleData& module : modules) {
        isFound = isFound || HasNamedEvent(*module.rig->program, name);
    }

    if (isFound) {
        return {name, RigHierarchy::NoModule};
    }

    if (modules.IsEmpty() || name.IsNone()) {
        return {};
    }

    const auto text = program->Names().Acquire(name);
    return text ? FindModuleEvent(text.Value().View()) : ControlRigEventTarget{};
}

ControlRigEventTarget ControlRigData::FindEvent(StringView text) const noexcept {
    if (const auto name = program->Names().TryFind(text); name) {
        return FindEvent(name.Value());
    }

    return FindModuleEvent(text);
}

ControlRigEventTarget ControlRigData::FindModuleEvent(StringView text) const noexcept {
    const StringView prefix = RigModuleNameOf(text);
    if (prefix.IsEmpty()) {
        return {};
    }

    const NamePool& names = program->Names();
    const usize first = prefix.ByteCount() + 1;
    const auto owner = names.TryFind(prefix);
    const auto event = names.TryFind(StringView(text.Data() + first, text.ByteCount() - first));
    for (uint32 module = 0; owner && event && module < modules.Size(); ++module) {
        if (modules[module].name == owner.Value()) {
            return HasNamedEvent(*modules[module].rig->program, event.Value())
                       ? ControlRigEventTarget{event.Value(), module}
                       : ControlRigEventTarget{};
        }
    }

    return {};
}

bool ControlRigData::ChangesWithoutInput() const noexcept {
    bool changes = program->ChangesWithoutInput();
    for (const ControlRigModuleData& module : modules) {
        changes = changes || module.rig->program->ChangesWithoutInput();
    }

    return changes;
}

uint32 ControlRigData::FindVariable(Name name) const noexcept {
    if (const uint32 own = program->FindVariable(name); own != RigProgram::NoIndex) {
        return own;
    }

    for (const ControlRigModuleData& module : modules) {
        for (uint32 index = 0; index < module.variableNames.Size(); ++index) {
            if (module.variableNames[index] == name) {
                return module.firstVariable + index;
            }
        }
    }

    return RigProgram::NoIndex;
}

Result<void> ReadControlRigData(const ControlRig& rig, NamePool& names, ControlRigData& out,
                                const RigNodeRegistry& nodes, const ControlRigModuleRigs* modules,
                                Array<ControlRigModuleProblem>* moduleProblems) noexcept {
    if (moduleProblems != nullptr) {
        moduleProblems->Clear();
    }

    if (rig.program.IsEmpty()) {
        Log::Error(LogControlRig, "Control rig {Asset} is not compiled", rig.Id());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = out.hierarchy.GetAllocator();
    ControlRigData data(allocator);
    data.asset = rig.Id();
    Array<ControlRigProblem> problems(allocator);
    if (auto built = BuildRigHierarchy(rig, data.hierarchy, &problems); !built) {
        for (const ControlRigProblem& problem : problems) {
            LogProblem(rig, problem, names);
        }

        return built;
    }

    if (auto read = ReadPreview(rig, data.connections); !read) {
        return read;
    }

    for (const ControlRigElement& element : rig.elements) {
        if (!element.isFromSkeleton || element.kind != RigElementKind::Bone) {
            continue;
        }

        const RigElementKey key{element.kind, element.name};
        if (auto added = data.skeletonBones.TryPushBack(data.hierarchy.Find(key)); !added) {
            return added;
        }
    }

    auto program = LoadRigProgram(rig.program.View(), nodes, names, allocator);
    if (!program) {
        Log::Error(LogControlRig, "The program of control rig {Asset} cannot be loaded ({Error})",
                   rig.Id(), ErrorCodeName(program.Error()));
        return Result<void>::Failure(program.Error());
    }

    data.program = Move(program.Value());
    ControlRigModuleRigs listed(allocator);
    if (modules == nullptr) {
        if (auto opened = listed.OpenWithoutRigs(rig); !opened) {
            return opened;
        }

        modules = &listed;
    }

    if (!modules->Views().IsEmpty()) {
        if (auto read = ReadModules(rig, *modules, names, nodes, data, moduleProblems); !read) {
            return read;
        }
    }

    out = Move(data);
    return Result<void>::Success();
}

} // namespace rocks
