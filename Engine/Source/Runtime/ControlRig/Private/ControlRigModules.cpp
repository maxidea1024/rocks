#include "ControlRigModuleRigReader.h"
#include "Nodes/RigNameText.h"
#include "Nodes/RigValueConversion.h"

#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigModules.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {
namespace control_rig_modules {

using Kind = ControlRigModuleProblem::Kind;
using Variable = ControlRigModuleRig::Variable;

constexpr uint32 NoModule = RigHierarchy::NoModule;
constexpr uint32 NoIndex = ControlRigModuleRig::NoIndex;

bool IsEmptyName(Name name) noexcept {
    return !name.IsValid() || name.IsNone();
}

uint32 FindVariable(Span<const Variable> variables, Name name) noexcept {
    for (uint32 index = 0; index < variables.Size(); ++index) {
        if (variables[index].name == name) {
            return index;
        }
    }

    return NoIndex;
}

// 열거형의 이름은 둘 다 알 때만 견준다.
bool IsSameEnum(Name left, Name right) noexcept {
    return IsEmptyName(left) || IsEmptyName(right) || left == right;
}

// 핀을 이을 때와 같다. 배열은 원소의 타입이 같아야 한다.
bool CanBind(const Variable& source, const Variable& target) noexcept {
    if (source.isArray != target.isArray) {
        return false;
    }

    if (source.type == target.type) {
        return source.type != RigValueType::Enum || IsSameEnum(source.enumType, target.enumType);
    }

    return !source.isArray && rig_nodes::CanConvertValue(source.type, target.type);
}

// 잘못을 만나면 적고 다음으로 간다. 돌려주는 오류는 할당처럼 에셋을 고쳐도 남는 것뿐이다. 모듈의
// 번호는 두 가지다: entry는 에셋의 목록의 번호이고, module은 도는 차례의 번호다.
class ModulesReader {
public:
    ModulesReader(const ControlRigModulesInput& input, Array<ControlRigModuleData>& out,
                  Array<ControlRigModuleProblem>& problems) noexcept
        : input_(input), out_(out), problems_(problems), allocator_(out.GetAllocator()),
          entries_(allocator_), parents_(allocator_), order_(allocator_), places_(allocator_),
          keys_(allocator_), text_(allocator_) {
    }

    Result<void> Read() noexcept;

private:
    Result<void> Report(Kind kind, uint32 entry, Name name = Name(),
                        uint32 item = ControlRigModuleProblem::None) noexcept {
        const ControlRigModuleProblem problem{kind, entry, item, name};
        hasErrors_ = hasErrors_ || problem.IsError();
        return problems_.TryPushBack(problem);
    }

    const ControlRigModuleEntry& Entry(uint32 module) const noexcept {
        return input_.rig.modules[order_[module]];
    }

    Result<void> ReadNames() noexcept;
    Result<void> ReadParents() noexcept;
    // 부모가 앞이고, 부모가 같으면 목록의 차례다.
    Result<void> OrderModules() noexcept;
    Result<void> OpenModules() noexcept;
    Result<void> OpenModule(uint32 module) noexcept;
    // 앞의 모듈이 같은 에셋을 이미 읽었으면 그것이다.
    Result<SharedPtr<const ControlRigModuleRig>> ReadRig(uint32 module,
                                                         const ControlRig& rig) noexcept;
    Result<void> NameContents(uint32 module) noexcept;
    // 모듈 이름을 앞에 붙인 이름이다. 너무 길면 알리고 빈 이름을 준다.
    Result<Name> FullName(uint32 module, Name name) noexcept;
    Result<void> ReadConnections(uint32 module) noexcept;
    Result<void> ReadConnection(uint32 module, uint32 item, Span<bool> connected) noexcept;
    // 대상을 가진 모듈이다. 조립 rig 자신이나 메시의 것이면 NoModule이다.
    Result<uint32> FindOwner(const RigElementKey& key) noexcept;
    Result<void> ReadValues(uint32 module) noexcept;
    Result<void> ReadBindings(uint32 module) noexcept;
    Result<void> ReadBinding(uint32 module, uint32 item) noexcept;
    Result<void> FindBindingCycles() noexcept;

    Span<const Variable> VariablesOf(uint32 module) const noexcept {
        return module == NoModule ? input_.variables : out_[module].rig->variables.View();
    }

    // (module, variable)이 값을 받는 이음이다. 없으면 nullptr이다.
    const ControlRigModuleData::Binding* FindBinding(uint32 module, uint32 variable) const noexcept;

    const ControlRigModulesInput& input_;
    Array<ControlRigModuleData>& out_;
    Array<ControlRigModuleProblem>& problems_;
    Allocator& allocator_;
    // 이름마다 entry다. 겹치면 앞의 것이다.
    HashMap<Name, uint32> entries_;
    // entry마다 부모의 entry다.
    Array<uint32> parents_;
    // 도는 차례의 entry들이다.
    Array<uint32> order_;
    // entry마다 도는 차례의 번호다.
    Array<uint32> places_;
    Array<RigElementKey> keys_;
    StringBuilder<> text_;
    bool hasErrors_ = false;
};

Result<void> ModulesReader::Read() noexcept {
    if (input_.rig.modules.Size() == 0) {
        return Result<void>::Success();
    }

    if (!input_.rig.connectors.IsEmpty()) {
        if (auto reported = Report(Kind::HasConnectors, ControlRigModuleProblem::None); !reported) {
            return reported;
        }
    }

    if (input_.rig.modules.Size() > RigHierarchy::MaxModules) {
        auto reported = Report(Kind::TooManyModules, ControlRigModuleProblem::None);
        return reported ? Result<void>::Failure(ErrorCode::InvalidArgument) : Move(reported);
    }

    using Step = Result<void> (ModulesReader::*)() noexcept;
    constexpr Step Steps[] = {&ModulesReader::ReadNames, &ModulesReader::ReadParents,
                              &ModulesReader::OrderModules, &ModulesReader::OpenModules};
    for (const Step step : Steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }
    }

    // 이음은 뒤의 모듈도 가리킬 수 있으므로 모두 연 뒤에 읽는다.
    using ModuleStep = Result<void> (ModulesReader::*)(uint32) noexcept;
    constexpr ModuleStep ModuleSteps[] = {&ModulesReader::NameContents,
                                          &ModulesReader::ReadConnections,
                                          &ModulesReader::ReadValues, &ModulesReader::ReadBindings};
    for (const ModuleStep step : ModuleSteps) {
        for (uint32 module = 0; module < out_.Size(); ++module) {
            if (!out_[module].rig) {
                continue;
            }

            if (auto done = (this->*step)(module); !done) {
                return done;
            }
        }
    }

    if (auto done = FindBindingCycles(); !done) {
        return done;
    }

    return hasErrors_ ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

Result<void> ModulesReader::ReadNames() noexcept {
    for (uint32 entry = 0; entry < input_.rig.modules.Size(); ++entry) {
        const Name name = input_.rig.modules[entry].name;
        bool isValid = !IsEmptyName(name);
        if (isValid) {
            auto text = input_.names.Acquire(name);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            const StringView view = text.Value().View();
            isValid = rig_nodes::WithoutModuleName(view).ByteCount() == view.ByteCount();
        }

        if (!isValid) {
            if (auto reported = Report(Kind::InvalidName, entry, name); !reported) {
                return reported;
            }

            continue;
        }

        auto added = entries_.FindOrAdd(name, uint32(entry));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
            if (auto reported = Report(Kind::RepeatedName, entry, name); !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::ReadParents() noexcept {
    for (uint32 entry = 0; entry < input_.rig.modules.Size(); ++entry) {
        const Name parent = input_.rig.modules[entry].parent;
        const uint32* const found = IsEmptyName(parent) ? nullptr : entries_.Find(parent);
        if (auto pushed = parents_.TryPushBack(found != nullptr ? *found : NoModule); !pushed) {
            return pushed;
        }

        if (IsEmptyName(parent) || found != nullptr) {
            continue;
        }

        if (auto reported = Report(Kind::UnknownParent, entry, parent); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::OrderModules() noexcept {
    const auto count = static_cast<uint32>(parents_.Size());
    if (auto resized = places_.TryResize(count); !resized) {
        return resized;
    }

    if (auto reserved = order_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32& place : places_) {
        place = NoModule;
    }

    const auto visit = [&](uint32 entry) noexcept {
        places_[entry] = static_cast<uint32>(order_.Size());
        (void)order_.TryPushBack(uint32(entry));
    };
    // 방금 온 모듈에서 아직 가지 않은 첫 자식으로 내려가고, 없으면 부모로 돌아간다. 모듈이 256개를
    // 넘지 않아 훑어도 된다.
    const auto descend = [&](uint32 root) noexcept {
        visit(root);
        uint32 current = root;
        while (current != NoModule) {
            uint32 child = 0;
            while (child < count && (parents_[child] != current || places_[child] != NoModule)) {
                ++child;
            }

            if (child < count) {
                visit(child);
                current = child;
            } else {
                current = current == root ? NoModule : parents_[current];
            }
        }
    };
    for (uint32 entry = 0; entry < count; ++entry) {
        if (parents_[entry] == NoModule) {
            descend(entry);
        }
    }

    // 뿌리에서 닿지 못했으면 부모를 따라 올라가다 돌고 있다. 나머지 잘못도 보게 뿌리로 삼는다.
    for (uint32 entry = 0; entry < count; ++entry) {
        if (places_[entry] != NoModule) {
            continue;
        }

        if (auto reported = Report(Kind::ParentCycle, entry, input_.rig.modules[entry].name);
            !reported) {
            return reported;
        }

        parents_[entry] = NoModule;
        descend(entry);
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::OpenModules() noexcept {
    if (auto reserved = out_.TryReserve(order_.Size()); !reserved) {
        return reserved;
    }

    uint32 firstVariable = static_cast<uint32>(input_.variables.Size());
    for (uint32 module = 0; module < order_.Size(); ++module) {
        ControlRigModuleData data(allocator_);
        data.name = Entry(module).name;
        data.entry = order_[module];
        const uint32 parent = parents_[data.entry];
        data.parent = parent != NoModule ? places_[parent] : NoModule;
        (void)out_.TryPushBack(Move(data));
        if (auto opened = OpenModule(module); !opened) {
            return opened;
        }

        out_[module].firstVariable = firstVariable;
        if (out_[module].rig) {
            firstVariable += static_cast<uint32>(out_[module].rig->variables.Size());
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::OpenModule(uint32 module) noexcept {
    const uint32 entry = order_[module];
    const ControlRig* const rig = input_.modules.Rig(entry);
    if (rig == nullptr) {
        return Report(Kind::MissingRig, entry);
    }

    if (rig == &input_.rig) {
        return Report(Kind::SelfRig, entry);
    }

    if (rig->connectors.IsEmpty() || rig->modules.Size() != 0) {
        return Report(Kind::NotModuleRig, entry);
    }

    auto read = ReadRig(module, *rig);
    if (!read) {
        return read.Error() == ErrorCode::InvalidArgument ? Report(Kind::BrokenRig, entry)
                                                          : Result<void>::Failure(read.Error());
    }

    out_[module].rig = Move(read.Value());
    return Result<void>::Success();
}

Result<SharedPtr<const ControlRigModuleRig>>
ModulesReader::ReadRig(uint32 module, const ControlRig& rig) noexcept {
    for (uint32 earlier = 0; earlier < module; ++earlier) {
        if (out_[earlier].rig && input_.modules.Rig(order_[earlier]) == &rig) {
            return Result<SharedPtr<const ControlRigModuleRig>>::Success(
                SharedPtr<const ControlRigModuleRig>(out_[earlier].rig));
        }
    }

    return ReadControlRigModuleRig(rig, input_.nodes, input_.names, allocator_);
}

Result<void> ModulesReader::NameContents(uint32 module) noexcept {
    ControlRigModuleData& data = out_[module];
    for (const ControlRigElement& element : data.rig->elements) {
        auto name = FullName(module, element.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (input_.hierarchy.Find({element.kind, name.Value()}) != RigHierarchy::NoElement) {
            if (auto reported = Report(Kind::TakenName, data.entry, element.name); !reported) {
                return reported;
            }
        }

        if (auto pushed = data.elementNames.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    for (const Variable& variable : data.rig->variables) {
        auto name = FullName(module, variable.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = data.variableNames.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<Name> ModulesReader::FullName(uint32 module, Name name) noexcept {
    auto prefix = input_.names.Acquire(out_[module].name);
    if (!prefix) {
        return Result<Name>::Failure(prefix.Error());
    }

    auto suffix = input_.names.Acquire(name);
    if (!suffix) {
        return Result<Name>::Failure(suffix.Error());
    }

    if (prefix.Value().View().ByteCount() + 1 + suffix.Value().View().ByteCount() >
        RigNodeContext::MaxNameBytes) {
        auto reported = Report(Kind::NameTooLong, out_[module].entry, name);
        return reported ? Result<Name>::Success(Name()) : Result<Name>::Failure(reported.Error());
    }

    text_.Clear();
    auto built = text_.TryAppendFormat("{}/{}", prefix.Value().View(), suffix.Value().View());
    return built ? input_.names.TryIntern(text_.View()) : Result<Name>::Failure(built.Error());
}

Result<void> ModulesReader::ReadConnections(uint32 module) noexcept {
    const ControlRigModuleRig& rig = *out_[module].rig;
    Array<bool> connected(allocator_);
    if (auto resized = connected.TryResize(rig.connectors.Size()); !resized) {
        return resized;
    }

    for (bool& value : connected) {
        value = false;
    }

    for (uint32 item = 0; item < Entry(module).connections.Size(); ++item) {
        if (auto read = ReadConnection(module, item, connected.View()); !read) {
            return read;
        }
    }

    for (uint32 index = 0; index < connected.Size(); ++index) {
        if (connected[index] || rig.connectors[index].isOptional) {
            continue;
        }

        if (auto reported = Report(Kind::Unconnected, order_[module], rig.connectors[index].name);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::ReadConnection(uint32 module, uint32 item,
                                           Span<bool> connected) noexcept {
    const uint32 entry = order_[module];
    const ControlRigModuleConnection& connection = Entry(module).connections[item];
    const uint32 index = out_[module].rig->FindConnector(connection.connector);
    if (index == NoIndex) {
        return Report(Kind::UnknownConnector, entry, connection.connector, item);
    }

    // 끊은 자리다.
    if (connection.targets.IsEmpty()) {
        return Result<void>::Success();
    }

    if (connected[index]) {
        return Report(Kind::RepeatedConnection, entry, connection.connector, item);
    }

    const ControlRigModuleRig::Connector& connector = out_[module].rig->connectors[index];
    if (connection.targets.Size() != 1 && !connector.isArray) {
        return Report(Kind::TooManyTargets, entry, connection.connector, item);
    }

    keys_.Clear();
    for (const ControlRigTarget& target : connection.targets) {
        if (static_cast<uint32>(target.kind) >= RigElementKindCount || IsEmptyName(target.name)) {
            return Report(Kind::InvalidTarget, entry, connection.connector, item);
        }

        auto owner = FindOwner(target.Key());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (!connector.isAfterConstruction && owner.Value() != NoModule &&
            owner.Value() >= module) {
            return Report(Kind::LaterTarget, entry, connection.connector, item);
        }

        if (auto pushed = keys_.TryPushBack(target.Key()); !pushed) {
            return pushed;
        }
    }

    connected[index] = true;
    return out_[module].connections.Add(connection.connector, keys_.View(),
                                        connector.isAfterConstruction);
}

Result<uint32> ModulesReader::FindOwner(const RigElementKey& key) noexcept {
    using Found = Result<uint32>;
    // 메시의 본에는 '/'가 든 이름이 있을 수 있다.
    if (input_.hierarchy.Find(key) != RigHierarchy::NoElement) {
        return Found::Success(uint32(NoModule));
    }

    auto lease = input_.names.Acquire(key.name);
    if (!lease) {
        return Found::Failure(lease.Error());
    }

    const StringView text = lease.Value().View();
    usize end = 0;
    while (end < text.ByteCount() && text.Data()[end] != rig_nodes::ModuleSeparator) {
        ++end;
    }

    if (end == text.ByteCount()) {
        return Found::Success(uint32(NoModule));
    }

    auto name = input_.names.TryFind(StringView(text.Data(), end));
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Found::Success(uint32(NoModule))
                                                   : Found::Failure(name.Error());
    }

    const uint32* const entry = entries_.Find(name.Value());
    return Found::Success(uint32(entry != nullptr ? places_[*entry] : NoModule));
}

Result<void> ModulesReader::ReadValues(uint32 module) noexcept {
    ControlRigModuleData& data = out_[module];
    const Span<const Variable> variables = data.rig->variables.View();
    for (uint32 item = 0; item < Entry(module).values.Size(); ++item) {
        const ControlRigModuleValue& source = Entry(module).values[item];
        const auto report = [&](Kind kind) noexcept {
            return Report(kind, data.entry, source.variable, item);
        };
        const uint32 index = FindVariable(variables, source.variable);
        if (index == NoIndex || !variables[index].isPublic) {
            if (auto reported = report(Kind::UnknownValue); !reported) {
                return reported;
            }

            continue;
        }

        bool isRepeated = false;
        for (const ControlRigModuleData::Value& earlier : data.values) {
            isRepeated = isRepeated || earlier.variable == index;
        }

        if (isRepeated) {
            if (auto reported = report(Kind::RepeatedValue); !reported) {
                return reported;
            }

            continue;
        }

        ControlRigModuleData::Value value(allocator_);
        value.variable = index;
        auto read = Result<void>::Failure(ErrorCode::InvalidArgument);
        if (source.type == variables[index].type && source.isArray == variables[index].isArray &&
            (source.type != RigValueType::Enum ||
             IsSameEnum(source.enumType, variables[index].enumType))) {
            read = ReadControlRigValue(source.value, source.type, source.isArray, value.value);
        }

        if (!read) {
            auto reported =
                read.Error() == ErrorCode::InvalidArgument ? report(Kind::WrongValue) : Move(read);
            if (!reported) {
                return reported;
            }

            continue;
        }

        if (auto pushed = data.values.TryPushBack(Move(value)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::ReadBindings(uint32 module) noexcept {
    for (uint32 item = 0; item < Entry(module).bindings.Size(); ++item) {
        if (auto read = ReadBinding(module, item); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ModulesReader::ReadBinding(uint32 module, uint32 item) noexcept {
    ControlRigModuleData& data = out_[module];
    const ControlRigModuleBinding& source = Entry(module).bindings[item];
    const auto report = [&](Kind kind, Name name) noexcept {
        return Report(kind, data.entry, name, item);
    };
    const Span<const Variable> variables = data.rig->variables.View();
    ControlRigModuleData::Binding binding;
    binding.variable = FindVariable(variables, source.variable);
    if (binding.variable == NoIndex || !variables[binding.variable].isPublic) {
        return report(Kind::UnknownBinding, source.variable);
    }

    if (FindBinding(module, binding.variable) != nullptr) {
        return report(Kind::RepeatedBinding, source.variable);
    }

    if (!IsEmptyName(source.sourceModule)) {
        const uint32* const entry = entries_.Find(source.sourceModule);
        if (entry == nullptr) {
            return report(Kind::UnknownSource, source.sourceModule);
        }

        binding.sourceModule = places_[*entry];
        if (!out_[binding.sourceModule].rig) {
            // 열지 못한 까닭을 이미 알렸다.
            return Result<void>::Success();
        }
    }

    const Span<const Variable> sources = VariablesOf(binding.sourceModule);
    binding.sourceVariable = FindVariable(sources, source.sourceVariable);
    if (binding.sourceVariable == NoIndex ||
        (binding.sourceModule != NoModule && !sources[binding.sourceVariable].isPublic)) {
        return report(Kind::UnknownSource, source.sourceVariable);
    }

    if (!CanBind(sources[binding.sourceVariable], variables[binding.variable])) {
        return report(Kind::WrongBinding, source.variable);
    }

    if (binding.sourceModule != NoModule && binding.sourceModule >= module) {
        if (auto reported = report(Kind::LaterSource, source.sourceVariable); !reported) {
            return reported;
        }
    }

    return data.bindings.TryPushBack(binding);
}

const ControlRigModuleData::Binding* ModulesReader::FindBinding(uint32 module,
                                                                uint32 variable) const noexcept {
    if (module == NoModule) {
        return nullptr;
    }

    for (const ControlRigModuleData::Binding& binding : out_[module].bindings) {
        if (binding.variable == variable) {
            return &binding;
        }
    }

    return nullptr;
}

Result<void> ModulesReader::FindBindingCycles() noexcept {
    usize count = 0;
    for (const ControlRigModuleData& data : out_) {
        count += data.bindings.Size();
    }

    for (uint32 module = 0; module < out_.Size(); ++module) {
        for (const ControlRigModuleData::Binding& first : out_[module].bindings) {
            const ControlRigModuleData::Binding* current = &first;
            for (usize step = 0; step < count && current != nullptr; ++step) {
                current = FindBinding(current->sourceModule, current->sourceVariable);
                if (current == &first) {
                    break;
                }
            }

            if (current != &first) {
                continue;
            }

            // 쓰지 못한 항목이 앞에 있으면 번호가 에셋과 다르다.
            const Name variable = out_[module].rig->variables[first.variable].name;
            const Array<ControlRigModuleBinding>& sources = Entry(module).bindings;
            uint32 item = 0;
            while (sources[item].variable != variable) {
                ++item;
            }

            if (auto reported = Report(Kind::BindingCycle, out_[module].entry, variable, item);
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace control_rig_modules

Result<void> ReadControlRigModules(const ControlRigModulesInput& input,
                                   Array<ControlRigModuleData>& out,
                                   Array<ControlRigModuleProblem>& problems) noexcept {
    out.Clear();
    problems.Clear();
    auto read = control_rig_modules::ModulesReader(input, out, problems).Read();
    if (!read) {
        out.Clear();
    }

    return read;
}

const char* DescribeControlRigModuleProblem(ControlRigModuleProblem::Kind kind) noexcept {
    using Kind = ControlRigModuleProblem::Kind;
    switch (kind) {
    case Kind::HasConnectors:
        return "a rig with modules cannot have connectors";
    case Kind::TooManyModules:
        return "the rig has too many modules";
    case Kind::InvalidName:
        return "the module name is empty or contains '/'";
    case Kind::RepeatedName:
        return "an earlier module has the same name";
    case Kind::MissingRig:
        return "the module has no rig or the rig cannot be found";
    case Kind::SelfRig:
        return "the module uses the rig it is in";
    case Kind::NotModuleRig:
        return "the rig of the module has no connectors or has modules itself";
    case Kind::BrokenRig:
        return "the rig of the module has errors or is not compiled";
    case Kind::UnknownParent:
        return "the parent module does not exist";
    case Kind::ParentCycle:
        return "the module is its own parent through other modules";
    case Kind::NameTooLong:
        return "the name is too long with the module name in front";
    case Kind::TakenName:
        return "the rig already has an element with the full name";
    case Kind::InvalidTarget:
        return "a target of the connector has no name or cannot be connected";
    case Kind::LaterTarget:
        return "a target of the connector belongs to this module or to one that runs later";
    case Kind::BindingCycle:
        return "the variable receives its own value through other variables";
    case Kind::Unconnected:
        return "the connector is not connected; the module will not run";
    case Kind::UnknownConnector:
        return "the rig of the module has no such connector";
    case Kind::RepeatedConnection:
        return "the connector is already connected";
    case Kind::TooManyTargets:
        return "the connector takes only one target";
    case Kind::UnknownValue:
        return "a value is given to a variable that does not exist or is not public";
    case Kind::RepeatedValue:
        return "the variable already has a value";
    case Kind::WrongValue:
        return "the value does not fit the type of the variable";
    case Kind::UnknownBinding:
        return "the bound variable does not exist or is not public";
    case Kind::RepeatedBinding:
        return "the variable is already bound";
    case Kind::UnknownSource:
        return "the module or variable to read from does not exist or is not public";
    case Kind::WrongBinding:
        return "the types of the bound variables do not match";
    case Kind::LaterSource:
        return "the value comes from a module that runs later, so it is one event old";
    }

    return "";
}

} // namespace rocks
