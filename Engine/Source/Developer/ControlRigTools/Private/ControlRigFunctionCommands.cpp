#include "ControlRigCallTarget.h"
#include "ControlRigCallUpdate.h"
#include "ControlRigFunctionNames.h"
#include "ControlRigNodeBuilder.h"

#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <ControlRig/ControlRigVariable.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionCommands.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionOutputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

namespace {

using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr StringView FunctionNameField = "name";
constexpr StringView PureField = "isPure";
constexpr StringView InputsField = "inputs";
constexpr StringView OutputsField = "outputs";

const TypeSchema& InputSchema() noexcept {
    return GeneratedType<ControlRigFunctionInputProperties>::Schema();
}

const TypeSchema& OutputSchema() noexcept {
    return GeneratedType<ControlRigFunctionOutputProperties>::Schema();
}

// function이 아닌 함수의 이름과 겹치지 않는 이름이다.
Result<void> ChooseFunctionName(const nodegraph::GraphDocument& document,
                                const ControlRigCatalog& catalog, Guid function, StringView name,
                                StringBuilder<>& out, Allocator& allocator) noexcept {
    ControlRigUniqueNames names(allocator);
    auto added = names.AddFunctions(document, catalog, function);
    return added ? names.Choose(name, ControlRigDefaultFunctionName, out) : Move(added);
}

bool HasGuid(Span<const Guid> ids, Guid id) noexcept {
    for (const Guid& each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

// 함수의 출력에 그대로 남는 핀의 id다. 새 입력에 같은 것이 있으면 출력을 복사한 것이다. 없는 노드의
// 속성은 비어 있다.
Result<void> CollectKeptOutputs(Span<const uint8> oldInput, Span<const uint8> oldOutput,
                                Span<const uint8> output, Array<Guid>& out) noexcept {
    if (oldOutput.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.GetAllocator();
    Array<ControlRigFunctionPinRecord> inputs(allocator);
    Array<ControlRigFunctionPinRecord> before(allocator);
    Array<ControlRigFunctionPinRecord> after(allocator);
    if (auto read = ReadControlRigFunctionPins(InputSchema(), oldInput, InputsField, inputs);
        !read) {
        return read;
    }

    if (auto read = ReadControlRigFunctionPins(OutputSchema(), oldOutput, OutputsField, before);
        !read) {
        return read;
    }

    if (auto read = ReadControlRigFunctionPins(OutputSchema(), output, OutputsField, after);
        !read) {
        return read;
    }

    const auto has = [](const Array<ControlRigFunctionPinRecord>& pins, Guid id) noexcept {
        for (const ControlRigFunctionPinRecord& pin : pins) {
            if (pin.id == id) {
                return true;
            }
        }

        return false;
    };
    for (const ControlRigFunctionPinRecord& pin : after) {
        if (!has(before, pin.id) || has(inputs, pin.id)) {
            continue;
        }

        if (auto added = out.TryPushBack(pin.id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 속성에 적힌 핀의 목록이다. 빈 id와 앞에서 쓴 id를 새것으로 바꾼다.
class PinIdFixer {
public:
    PinIdFixer(nodegraph::GraphIdSource& ids, Allocator& allocator) noexcept
        : ids_(ids), used_(allocator), records_(allocator) {
    }

    // field의 핀들을 Records에 담는다. taken은 다른 목록의 핀이 갖는 id다. 하나라도 바꿨으면
    // 참이다. 오류: 속성, 발급, 할당의 오류.
    Result<bool> Read(NodePropertyReader& properties, StringView field,
                      Span<const Guid> taken) noexcept {
        records_.Clear();
        const TypeSchema& schema = GeneratedType<ControlRigFunctionPin>::Schema();
        auto list = properties.OpenStructArray(field, schema);
        if (!list) {
            return Result<bool>::Failure(list.Error());
        }

        bool isChanged = false;
        for (usize index = 0; index < list.Value().Count(); ++index) {
            auto pin = list.Value().Element(index);
            auto id = pin ? pin.Value().ReadGuid("id", Guid{}) : Result<Guid>::Failure(pin.Error());
            if (!id) {
                return Result<bool>::Failure(id.Error());
            }

            if (id.Value() == Guid{} || HasGuid(used_.View(), id.Value()) ||
                HasGuid(taken, id.Value())) {
                isChanged = true;
                id = ids_.Next();
                if (!id) {
                    return Result<bool>::Failure(id.Error());
                }
            }

            if (auto pushed = used_.TryPushBack(id.Value()); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            NodePropertyWriter writer(used_.GetAllocator(), schema);
            constexpr StringView Taken[] = {"id"};
            if (auto copied = writer.CopyFieldsExcept(pin.Value(), Taken); !copied) {
                return Result<bool>::Failure(copied.Error());
            }

            if (auto written = writer.WriteGuid("id", id.Value()); !written) {
                return Result<bool>::Failure(written.Error());
            }

            auto bytes = writer.Finish();
            if (!bytes) {
                return Result<bool>::Failure(bytes.Error());
            }

            if (auto pushed = records_.TryPushBack(Move(bytes.Value())); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        return Result<bool>::Success(isChanged);
    }

    Span<const Array<uint8>> Records() const noexcept {
        return records_.View();
    }

private:
    nodegraph::GraphIdSource& ids_;
    Array<Guid> used_;
    Array<Array<uint8>> records_;
};

// 함수의 두 노드 가운데 하나의 새 속성을 정한다. 고칠 것이 없는 필드는 받은 그대로 둔다.
struct SignatureSide {
    const TypeSchema& schema;
    StringView pinsField;
    // 새 이름이다. 끝의 노드에는 없다.
    StringView name;
    bool isPure = false;
};

Result<void> WriteSignatureSide(const SignatureSide& side, Span<const uint8> given,
                                Span<const Guid> taken, PinIdFixer& pins,
                                Array<uint8>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    auto properties = OpenRigNodeProperties(side.schema, given, allocator);
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    auto hasNewIds = pins.Read(properties.Value(), side.pinsField, taken);
    auto isPure = properties.Value().ReadBool(PureField, false);
    auto name = side.name.IsEmpty() ? Result<StringView>::Success(StringView())
                                    : properties.Value().ReadText(FunctionNameField);
    if (!hasNewIds || !isPure || !name) {
        return Result<void>::Failure(!hasNewIds ? hasNewIds.Error()
                                     : !isPure  ? isPure.Error()
                                                : name.Error());
    }

    const bool isRenamed = name.Value() != side.name;
    const bool changesPure = isPure.Value() != side.isPure;
    out.Clear();
    if (!hasNewIds.Value() && !isRenamed && !changesPure) {
        return out.TryAppend(given);
    }

    StringView written[3];
    usize count = 0;
    if (hasNewIds.Value()) {
        written[count++] = side.pinsField;
    }

    if (isRenamed) {
        written[count++] = FunctionNameField;
    }

    if (changesPure) {
        written[count++] = PureField;
    }

    NodePropertyWriter writer(allocator, side.schema);
    if (auto copied =
            writer.CopyFieldsExcept(properties.Value(), Span<const StringView>(written, count));
        !copied) {
        return copied;
    }

    if (hasNewIds.Value()) {
        if (auto added = writer.WriteRecordArray(
                side.pinsField, GeneratedType<ControlRigFunctionPin>::Schema(), pins.Records());
            !added) {
            return added;
        }
    }

    if (isRenamed) {
        if (auto added = writer.WriteText(FunctionNameField, side.name); !added) {
            return added;
        }
    }

    if (changesPure) {
        if (auto added = writer.WriteBool(PureField, side.isPure); !added) {
            return added;
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

// 시작 노드의 속성에서 지역 변수의 이름을 차례대로 읽는다. 글은 properties를 가리킨다.
Result<void> ReadLocalNames(Span<const uint8> properties, Array<StringView>& out) noexcept {
    auto reader = OpenRigNodeProperties(InputSchema(), properties, out.GetAllocator());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto locals =
        reader.Value().OpenStructArray("locals", GeneratedType<ControlRigVariable>::Schema());
    if (!locals) {
        return Result<void>::Failure(locals.Error());
    }

    for (usize index = 0; index < locals.Value().Count(); ++index) {
        auto local = locals.Value().Element(index);
        auto name = local ? local.Value().ReadText(FunctionNameField)
                          : Result<StringView>::Failure(local.Error());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = out.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

struct LocalRename {
    StringView from;
    StringView to;
};

// 지역 변수 하나의 이름만 바뀌었으면 그 이름들이다. 아니면 비어 있다.
LocalRename FindLocalRename(Span<const StringView> before, Span<const StringView> after) noexcept {
    if (before.Size() != after.Size()) {
        return {};
    }

    LocalRename found;
    for (usize index = 0; index < before.Size(); ++index) {
        if (before[index] == after[index]) {
            continue;
        }

        if (!found.from.IsEmpty() || before[index].IsEmpty() || after[index].IsEmpty()) {
            return {};
        }

        found = {before[index], after[index]};
    }

    // 다른 변수의 이름이 되면 두 변수를 가릴 수 없다.
    uint32 count = 0;
    for (const StringView& name : after) {
        count += IsSameControlRigName(name, found.to) ? 1 : 0;
    }

    return count == 1 ? found : LocalRename();
}

// 함수 안에서 지역 변수를 쓰는 노드의 이름을 바꾼다. 접힌 그래프 안의 것도 바꾼다.
Result<void> AddLocalRename(const nodegraph::GraphDocument& document,
                            const ControlRigCatalog& catalog, Guid function,
                            const LocalRename& rename, nodegraph::GraphCommandList& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    const TypeSchema& schema = GeneratedType<ControlRigVariableProperties>::Schema();
    const Name getter = catalog.FindName(ControlRigGetVariableNodeKey);
    const Name setter = catalog.FindName(ControlRigSetVariableNodeKey);
    for (const nodegraph::Graph& graph : document.graphs) {
        const nodegraph::Graph* const context = nodegraph::FindContextGraph(document, graph);
        if (context == nullptr || context->id != function) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != getter && node.type != setter) {
                continue;
            }

            auto properties =
                OpenRigNodeProperties(schema, node.properties.bytes.View(), allocator);
            auto isLocal = properties ? properties.Value().ReadBool("isLocal", false)
                                      : Result<bool>::Failure(properties.Error());
            auto name = isLocal ? properties.Value().ReadText(FunctionNameField)
                                : Result<StringView>::Failure(isLocal.Error());
            if (!name && name.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(name.Error());
            }

            // 읽을 수 없는 노드는 컴파일이 진단한다.
            if (!name || !isLocal.Value() || !IsSameControlRigName(name.Value(), rename.from)) {
                continue;
            }

            NodePropertyWriter writer(allocator, schema);
            constexpr StringView Taken[] = {FunctionNameField};
            if (auto copied = writer.CopyFieldsExcept(properties.Value(), Taken); !copied) {
                return copied;
            }

            if (auto written = writer.WriteText(FunctionNameField, rename.to); !written) {
                return written;
            }

            auto bytes = writer.Finish();
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            if (auto set = out.SetNodeProperties(graph.id, node.id, bytes.Value().View()); !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

// 끝의 노드가 없는 함수에 그것을 더한다. 실행 줄은 사용자가 잇는다.
Result<void> AddMissingOutput(const ControlRigCatalog& catalog,
                              const ControlRigFunctionNodes& function, Span<const uint8> properties,
                              nodegraph::GraphIdSource& ids,
                              nodegraph::GraphCommandList& out) noexcept {
    ControlRigNodeBuilder builder(catalog, function.graph->id, ids, out.GetAllocator(), out);
    auto added = builder.Add(ControlRigFunctionOutputNodeKey, ControlRigNodeBuilder::OutputPosition,
                             properties);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<usize> CountPins(const TypeSchema& schema, Span<const uint8> properties, StringView field,
                        Allocator& allocator) noexcept {
    auto reader = OpenRigNodeProperties(schema, properties, allocator);
    if (!reader) {
        return Result<usize>::Failure(reader.Error());
    }

    auto list =
        reader.Value().OpenStructArray(field, GeneratedType<ControlRigFunctionPin>::Schema());
    return list ? Result<usize>::Success(list.Value().Count())
                : Result<usize>::Failure(list.Error());
}

} // namespace

Result<Guid> BuildCreateFunctionCommands(const nodegraph::GraphReadView& view,
                                         const ControlRigCatalog& catalog, StringView name,
                                         nodegraph::GraphIdSource& ids,
                                         nodegraph::GraphCommandList& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    StringBuilder<> chosen(allocator);
    if (auto made = ChooseFunctionName(view.Document(), catalog, Guid{}, name, chosen, allocator);
        !made) {
        return Result<Guid>::Failure(made.Error());
    }

    auto id = ids.Next();
    if (!id) {
        return id;
    }

    if (auto added = out.AddGraph(id.Value(), nodegraph::GraphRole::DomainDefined,
                                  ControlRigFunctionGraphRole, chosen.View());
        !added) {
        return Result<Guid>::Failure(added.Error());
    }

    const usize first = out.Size();
    if (auto created = catalog.Schema().CreateDefaultNodes(
            nodegraph::GraphRole::DomainDefined, ControlRigFunctionGraphRole, id.Value(), ids, out);
        !created) {
        return Result<Guid>::Failure(created.Error());
    }

    NodePropertyWriter writer(allocator, InputSchema());
    if (auto written = writer.WriteText(FunctionNameField, chosen.View()); !written) {
        return Result<Guid>::Failure(written.Error());
    }

    auto properties = writer.Finish();
    if (!properties) {
        return Result<Guid>::Failure(properties.Error());
    }

    // 기본 노드의 첫째가 시작 노드다.
    const Guid input = out.View()[first].nodeData.id;
    auto set = out.SetNodeProperties(id.Value(), input, properties.Value().View());
    return set ? Move(id) : Result<Guid>::Failure(set.Error());
}

Result<void> BuildFunctionSignatureCommands(const nodegraph::GraphReadView& view,
                                            const ControlRigCatalog& catalog, Guid self,
                                            Guid function,
                                            const ControlRigFunctionSignature& signature,
                                            nodegraph::GraphIdSource& ids,
                                            nodegraph::GraphCommandList& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    const nodegraph::GraphDocument& document = view.Document();
    const ControlRigFunctionNodes old = FindControlRigFunction(document, function, catalog);
    if (!old.isValid) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Span<const uint8> oldInput = old.input->properties.bytes.View();
    const Span<const uint8> oldOutput =
        old.output != nullptr ? old.output->properties.bytes.View() : Span<const uint8>();
    const Span<const uint8> givenInput = signature.input.IsEmpty() ? oldInput : signature.input;
    const Span<const uint8> givenOutput = signature.output.IsEmpty() ? oldOutput : signature.output;
    auto properties = OpenRigNodeProperties(InputSchema(), givenInput, allocator);
    auto name = properties ? properties.Value().ReadText(FunctionNameField)
                           : Result<StringView>::Failure(properties.Error());
    auto isPure =
        name ? properties.Value().ReadBool(PureField, false) : Result<bool>::Failure(name.Error());
    if (isPure && signature.input.IsEmpty() && !signature.output.IsEmpty()) {
        auto output = OpenRigNodeProperties(OutputSchema(), signature.output, allocator);
        isPure = output ? output.Value().ReadBool(PureField, false)
                        : Result<bool>::Failure(output.Error());
    }

    if (!isPure) {
        return Result<void>::Failure(isPure.Error());
    }

    StringBuilder<> chosen(allocator);
    if (auto made =
            ChooseFunctionName(document, catalog, function, name.Value(), chosen, allocator);
        !made) {
        return made;
    }

    // 두 노드의 새 속성이다. 부르는 노드는 이것을 보고 맞춘다.
    nodegraph::GraphNode input(allocator);
    input.type = old.input->type;
    nodegraph::GraphNode output(allocator);
    PinIdFixer pins(ids, allocator);
    Array<Guid> kept(allocator);
    if (auto collected = CollectKeptOutputs(oldInput, oldOutput, givenOutput, kept); !collected) {
        return collected;
    }

    if (auto written =
            WriteSignatureSide({InputSchema(), InputsField, chosen.View(), isPure.Value()},
                               givenInput, kept.View(), pins, input.properties.bytes);
        !written) {
        return written;
    }

    ControlRigFunctionNodes changed = old;
    changed.input = &input;
    if (auto updated = AddControlRigPinOwnerUpdate(catalog, function, *old.input, InputsField,
                                                   input.properties.bytes.View(), out);
        !updated) {
        return updated;
    }

    if (!givenOutput.IsEmpty()) {
        output.type = catalog.FindName(ControlRigFunctionOutputNodeKey);
        if (auto written =
                WriteSignatureSide({OutputSchema(), OutputsField, StringView(), isPure.Value()},
                                   givenOutput, {}, pins, output.properties.bytes);
            !written) {
            return written;
        }

        const Span<const uint8> bytes = output.properties.bytes.View();
        auto count = CountPins(OutputSchema(), bytes, OutputsField, allocator);
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        if (old.output != nullptr) {
            if (auto updated = AddControlRigPinOwnerUpdate(catalog, function, *old.output,
                                                           OutputsField, bytes, out);
                !updated) {
                return updated;
            }

            changed.output = &output;
        } else if (count.Value() > 0) {
            if (auto added = AddMissingOutput(catalog, old, bytes, ids, out); !added) {
                return added;
            }

            changed.output = &output;
        }
    }

    auto before = OpenRigNodeProperties(InputSchema(), oldInput, allocator);
    auto oldName = before ? before.Value().ReadText(FunctionNameField)
                          : Result<StringView>::Failure(before.Error());
    if (!oldName) {
        return Result<void>::Failure(oldName.Error());
    }

    if (oldName.Value() != chosen.View()) {
        if (auto renamed = out.RenameGraph(function, chosen.View()); !renamed) {
            return renamed;
        }
    }

    Array<StringView> oldLocals(allocator);
    Array<StringView> newLocals(allocator);
    if (auto read = ReadLocalNames(oldInput, oldLocals); !read) {
        return read;
    }

    if (auto read = ReadLocalNames(input.properties.bytes.View(), newLocals); !read) {
        return read;
    }

    const LocalRename rename = FindLocalRename(oldLocals.View(), newLocals.View());
    if (!rename.from.IsEmpty()) {
        if (auto renamed = AddLocalRename(document, catalog, function, rename, out); !renamed) {
            return renamed;
        }
    }

    const Name call = catalog.FindName(ControlRigCallFunctionNodeKey);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != call) {
                continue;
            }

            auto target = ControlRigCallTarget::Read(node.properties.bytes.View(), allocator);
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            const Guid rig = target.Value().rig;
            if (target.Value().function != function || (rig != Guid{} && rig != self)) {
                continue;
            }

            if (auto updated = AddControlRigCallUpdate(catalog, graph.id, node, changed, out);
                !updated) {
                return updated;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BuildRefreshFunctionCallCommands(const nodegraph::GraphReadView& view,
                                              const ControlRigCatalog& catalog, Guid self,
                                              const ControlRigFunctionSource* functions, Guid only,
                                              nodegraph::GraphCommandList& out) noexcept {
    const Name call = catalog.FindName(ControlRigCallFunctionNodeKey);
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != call || (only != Guid{} && node.id != only)) {
                continue;
            }

            auto target =
                ControlRigCallTarget::Read(node.properties.bytes.View(), out.GetAllocator());
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            const Guid rig = target.Value().rig;
            const bool isOwn = rig == Guid{} || rig == self;
            const nodegraph::GraphDocument* const document = isOwn ? &view.Document()
                                                             : functions != nullptr
                                                                 ? functions->Find(rig)
                                                                 : nullptr;
            if (document == nullptr) {
                continue;
            }

            const ControlRigFunctionNodes function =
                FindControlRigFunction(*document, target.Value().function, catalog);
            if (!function.isValid) {
                continue;
            }

            if (auto updated = AddControlRigCallUpdate(catalog, graph.id, node, function, out);
                !updated) {
                return updated;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
