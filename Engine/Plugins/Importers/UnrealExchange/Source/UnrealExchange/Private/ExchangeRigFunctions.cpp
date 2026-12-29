#include "ExchangeRigFunctions.h"

#include <ControlRig/ControlRigValue.generated.h>
#include <ControlRig/ControlRigVariable.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionOutputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionPin.generated.h>
#include <ControlRigTools/ControlRigNodeFactory.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigTypeRecord.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>

#include "ExchangeContentGuid.h"
#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_functions {

using Row = ExchangeControlRigRow;

// 해시하는 글이다. 바꾸면 함수를 부르는 rig를 모두 다시 임포트해야 한다.
constexpr StringView FunctionRole = "rig:function";
constexpr StringView PinRole = "rig:function-pin";

Result<Guid> HashLower(Span<const StringView> parts, Allocator& allocator) noexcept {
    // 이름은 UE에서 대소문자를 가리지 않는다.
    Array<String> lowered(allocator);
    Array<StringView> views(allocator);
    for (const StringView part : parts) {
        String text(allocator);
        auto kept = text.TryAssign(part);
        text.ToLowerAscii();
        kept = kept ? lowered.TryPushBack(Move(text)) : Move(kept);
        if (!kept) {
            return Result<Guid>::Failure(kept.Error());
        }
    }

    for (const String& text : lowered) {
        if (auto kept = views.TryPushBack(text.View()); !kept) {
            return Result<Guid>::Failure(kept.Error());
        }
    }

    return Result<Guid>::Success(HashGuid<ContentHasher>(views.View()));
}

bool IsSameName(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() &&
           left.StartsWith(right, StringComparison::IgnoreAsciiCase);
}

} // namespace exchange_rig_functions

Result<Guid> ExchangeRigFunctions::FunctionId(StringView function, Allocator& allocator) noexcept {
    const StringView parts[] = {exchange_rig_functions::FunctionRole, function};
    return exchange_rig_functions::HashLower(parts, allocator);
}

Result<Guid> ExchangeRigFunctions::PinId(StringView function, StringView pin, StringView cell,
                                         bool isInput, Allocator& allocator) noexcept {
    const StringView parts[] = {exchange_rig_functions::PinRole, function, pin, cell,
                                isInput ? StringView("in") : StringView("out")};
    return exchange_rig_functions::HashLower(parts, allocator);
}

// --- 함수를 읽기 ---

Result<void> ExchangeRigFunctions::Read(ExchangeRigContext& context) noexcept {
    for (uint32 graph = 0; graph < input_.source.Graphs().Size(); ++graph) {
        if (input_.source.Graphs()[graph].role != ExchangeRigGraphRole::Function) {
            continue;
        }

        if (auto read = ReadFunction(graph, context); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigFunctions::ReadFunction(uint32 graph,
                                                ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_functions;

    const ExchangeRigSourceGraph& source = input_.source.Graphs()[graph];
    const JsonValue json = Member(source.json, "function");
    Item item;
    item.graph = graph;
    if (!ReadString(Member(json, "name"), item.name) || item.name.IsEmpty() ||
        !OptBool(Member(json, "isPublic"), item.isPublic) || !OptArray(Member(json, "pins"))) {
        return context.CorruptRow(Row::Graphs, source.path);
    }

    const Span<const ExchangeRigSourceNode> nodes = input_.source.NodesOf(source);
    for (uint32 index = 0; index < nodes.Size(); ++index) {
        if (nodes[index].kind == ExchangeRigNodeKind::FunctionEntry) {
            item.entry = source.firstNode + index;
        } else if (nodes[index].kind == ExchangeRigNodeKind::FunctionReturn) {
            item.end = source.firstNode + index;
        }
    }

    item.isPure = true;
    for (const ExchangeRigSourcePin& pin :
         input_.source.PinsOf(input_.source.Nodes()[item.entry])) {
        item.isPure = item.isPure && !pin.isExecute;
    }

    // 이름이 될 수 있는 글인지 본다.
    const auto name = input_.catalog.Names().TryIntern(item.name);
    const auto id = FunctionId(item.name, allocator_);
    if (!name || !id) {
        return name || name.Error() == ErrorCode::InvalidArgument
                   ? (name ? Result<void>::Failure(id.Error())
                           : context.CorruptRow(Row::Graphs, source.path))
                   : Result<void>::Failure(name.Error());
    }

    item.id = id.Value();
    const uint32 number = static_cast<uint32>(items_.Size());
    const auto named = byName_.Insert(item.id, number);
    const auto placed =
        named ? byGraph_.Insert(graph, number) : Result<InsertOutcome>::Failure(named.Error());
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    if (named.Value() == InsertOutcome::AlreadyPresent) {
        return context.CorruptRow(Row::Graphs, source.path);
    }

    Array<Array<uint8>> inputs(allocator_);
    Array<Array<uint8>> outputs(allocator_);
    auto done = WritePins(item, item.entry, true, context, inputs);
    done = done && item.end != ExchangeRigNone ? WritePins(item, item.end, false, context, outputs)
                                               : Move(done);
    if (!done) {
        return done;
    }

    item.hasOutputs = !outputs.IsEmpty();
    const auto input = WriteInput(item, inputs.View(), {});
    const auto output =
        input ? WriteOutput(item, outputs.View()) : Result<Array<uint8>>::Failure(input.Error());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // id는 문서 안에서만 다르면 된다.
    auto begin = MakeControlRigNode(input_.catalog, ControlRigFunctionInputNodeKey, Guid{0, 1},
                                    input.Value().View(), allocator_);
    auto end = begin ? MakeControlRigNode(input_.catalog, ControlRigFunctionOutputNodeKey,
                                          Guid{0, 2}, output.Value().View(), allocator_)
                     : Result<nodegraph::GraphNode>::Failure(begin.Error());
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    nodegraph::Graph made(allocator_);
    made.id = item.id;
    made.role = nodegraph::GraphRole::DomainDefined;
    made.domainRole = ControlRigFunctionGraphRole;
    done = made.nodes.TryPushBack(Move(begin.Value()));
    done = done ? made.nodes.TryPushBack(Move(end.Value())) : Move(done);
    done = done ? document_.graphs.TryPushBack(Move(made)) : Move(done);
    return done ? items_.TryPushBack(item) : Move(done);
}

Result<void> ExchangeRigFunctions::WritePins(const Item& item, uint32 node, bool isInput,
                                             ExchangeRigContext& context,
                                             Array<Array<uint8>>& records) noexcept {
    using namespace exchange_rig_functions;

    for (const ExchangeRigSourcePin& pin : input_.source.PinsOf(input_.source.Nodes()[node])) {
        if (pin.isExecute || pin.isOuterVariable) {
            continue;
        }

        ExchangeRigTypeRef type;
        Array<ExchangeRigCell> cells(allocator_);
        const auto isKnown = ExchangeRigTypeRef::Read(pin.json, type)
                                 ? input_.types.Flatten(type, cells)
                                 : Result<bool>::Success(false);
        if (!isKnown) {
            return Result<void>::Failure(isKnown.Error());
        }

        if (!isKnown.Value()) {
            if (auto warned = context.WarnItem(Row::Graphs, pin.name,
                                               "Rocks rigs have no value of the type of this "
                                               "function pin; the pin is not imported");
                !warned) {
                return warned;
            }

            continue;
        }

        for (const ExchangeRigCell& cell : cells) {
            StringBuilder<> name(allocator_);
            const auto written = cell.path.IsEmpty()
                                     ? name.TryAppend(pin.name)
                                     : name.TryAppendFormat("{}.{}", pin.name, cell.path.View());
            const auto id = written
                                ? PinId(item.name, pin.name, cell.path.View(), isInput, allocator_)
                                : Result<Guid>::Failure(written.Error());
            const auto value = !id       ? Result<Array<uint8>>::Failure(id.Error())
                               : isInput ? DefaultOf(item, pin.name, cell)
                                         : Result<Array<uint8>>::Success(Array<uint8>(allocator_));
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            auto record = WriteControlRigFunctionPin(
                input_.catalog.PinTypes(), id.Value(), name.View(),
                RigPinTypeOf(ExchangeRigValueType(cell.leaf), cell.isArray), value.Value().View(),
                allocator_);
            const auto kept = record ? records.TryPushBack(Move(record.Value()))
                                     : Result<void>::Failure(record.Error());
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> ExchangeRigFunctions::DefaultOf(const Item& item, StringView pin,
                                                     const ExchangeRigCell& cell) noexcept {
    using Written = Result<Array<uint8>>;
    const JsonValue pins =
        Member(Member(input_.source.Graphs()[item.graph].json, "function"), "pins");
    for (usize index = 0; pins.IsArray() && index < pins.Size(); ++index) {
        StringView name;
        if (!ReadString(Member(pins.At(index), "name"), name) ||
            name.ByteCount() != pin.ByteCount() ||
            !name.StartsWith(pin, StringComparison::IgnoreAsciiCase)) {
            continue;
        }

        ControlRigValue value(allocator_);
        const auto read = input_.values.Read(Member(pins.At(index), "value"), cell, value);
        if (!read) {
            return Written::Failure(read.Error());
        }

        return value.numbers.IsEmpty() && value.names.IsEmpty()
                   ? Written::Success(Array<uint8>(allocator_))
                   : WriteExchangeRigValue(value, input_.catalog.Names(), allocator_);
    }

    return Written::Success(Array<uint8>(allocator_));
}

Result<Array<uint8>>
ExchangeRigFunctions::WriteInput(const Item& item, Span<const Array<uint8>> pins,
                                 Span<const Array<uint8>> locals) const noexcept {
    const JsonValue json = Member(input_.source.Graphs()[item.graph].json, "function");
    StringView category;
    StringView keywords;
    StringView tooltip;
    (void)ReadString(Member(json, "category"), category);
    (void)ReadString(Member(json, "keywords"), keywords);
    (void)ReadString(Member(json, "description"), tooltip);
    nodegraph::NodePropertyWriter writer(
        allocator_, GeneratedType<ControlRigFunctionInputProperties>::Schema());
    auto written = writer.WriteText("name", item.name);
    written = written ? writer.WriteText("category", category) : Move(written);
    written = written ? writer.WriteText("keywords", keywords) : Move(written);
    written = written ? writer.WriteText("tooltip", tooltip) : Move(written);
    written =
        written ? writer.WriteBool("isPublic", item.isPublic && !item.isBroken) : Move(written);
    written = written ? writer.WriteBool("isPure", item.isPure) : Move(written);
    written = written ? writer.WriteRecordArray(
                            "inputs", GeneratedType<ControlRigFunctionPin>::Schema(), pins)
                      : Move(written);
    written = written ? writer.WriteRecordArray("locals",
                                                GeneratedType<ControlRigVariable>::Schema(), locals)
                      : Move(written);
    return written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
}

Result<Array<uint8>>
ExchangeRigFunctions::WriteOutput(const Item& item, Span<const Array<uint8>> pins) const noexcept {
    nodegraph::NodePropertyWriter writer(
        allocator_, GeneratedType<ControlRigFunctionOutputProperties>::Schema());
    auto written = writer.WriteBool("isPure", item.isPure);
    written = written ? writer.WriteRecordArray(
                            "outputs", GeneratedType<ControlRigFunctionPin>::Schema(), pins)
                      : Move(written);
    return written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
}

Result<Array<uint8>>
ExchangeRigFunctions::WriteLocal(const ControlRigVariable& variable) const noexcept {
    const auto name = input_.catalog.Names().Acquire(variable.name);
    const auto value =
        WriteExchangeRigValue(variable.defaultValue, input_.catalog.Names(), allocator_);
    if (!name || !value) {
        return Result<Array<uint8>>::Failure(name ? value.Error() : name.Error());
    }

    // 임포터가 만드는 변수의 타입에는 열거형이 없거나(정수가 된다) 숨은 변수의 것이다.
    nodegraph::NodePropertyWriter writer(allocator_, GeneratedType<ControlRigVariable>::Schema());
    auto written = writer.WriteText("name", name.Value().View());
    written = written ? writer.WriteEnum("type", variable.type) : Move(written);
    written = written ? writer.WriteBool("isArray", variable.isArray) : Move(written);
    if (written && !variable.enumType.IsNone()) {
        const auto enumType = input_.catalog.Names().Acquire(variable.enumType);
        written = enumType ? writer.WriteText("enumType", enumType.Value().View())
                           : Result<void>::Failure(enumType.Error());
    }

    if (written &&
        (!variable.defaultValue.numbers.IsEmpty() || !variable.defaultValue.names.IsEmpty())) {
        written = writer.WriteRecord("defaultValue", GeneratedType<ControlRigValue>::Schema(),
                                     value.Value().View());
    }

    return written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
}

Span<const uint8> ExchangeRigFunctions::InputProperties(uint32 graph) const noexcept {
    return document_.graphs[*byGraph_.Find(graph)].nodes[0].properties.bytes.View();
}

Span<const uint8> ExchangeRigFunctions::OutputProperties(uint32 graph) const noexcept {
    return document_.graphs[*byGraph_.Find(graph)].nodes[1].properties.bytes.View();
}

Result<void> ExchangeRigFunctions::UpdateInputs(ExchangeRigDraft& draft) const noexcept {
    const Name key = input_.catalog.FindName(ControlRigFunctionInputNodeKey);
    for (uint32 node = 0; node < draft.NodeCount(); ++node) {
        if (draft.TypeOf(node) != key) {
            continue;
        }

        const uint32 graph = draft.FunctionOf(node);
        const Item& item = items_[*byGraph_.Find(graph)];
        Array<Array<uint8>> locals(allocator_);
        for (const ControlRigVariable& variable : input_.variables.List(graph)) {
            auto record = WriteLocal(variable);
            const auto kept = record ? locals.TryPushBack(Move(record.Value()))
                                     : Result<void>::Failure(record.Error());
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }
        }

        // 핀은 처음 쓴 것에서 베낀다.
        auto reader =
            OpenRigNodeProperties(GeneratedType<ControlRigFunctionInputProperties>::Schema(),
                                  InputProperties(graph), allocator_);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        const StringView changed[] = {"isPublic", "locals"};
        nodegraph::NodePropertyWriter writer(
            allocator_, GeneratedType<ControlRigFunctionInputProperties>::Schema());
        auto written = writer.CopyFieldsExcept(reader.Value(), changed);
        const bool isPublic = item.isPublic && !item.isBroken && !item.isPrivate;
        written = written ? writer.WriteBool("isPublic", isPublic) : Move(written);
        written =
            written ? writer.WriteRecordArray("locals", GeneratedType<ControlRigVariable>::Schema(),
                                              locals.View())
                    : Move(written);
        const auto properties =
            written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
        const auto set = properties ? draft.SetProperties(node, properties.Value().View())
                                    : Result<void>::Failure(properties.Error());
        if (!set) {
            return Result<void>::Failure(set.Error());
        }
    }

    return Result<void>::Success();
}

// --- 부르기 ---

uint32 ExchangeRigFunctions::OwnCallee(uint32 node) const noexcept {
    const ExchangeRigSourceNode& source = input_.source.Nodes()[node];
    if (source.kind != ExchangeRigNodeKind::FunctionReference) {
        return ExchangeRigNone;
    }

    const JsonValue function = Member(source.json, "function");
    StringView owner;
    StringView name;
    (void)ReadString(Member(Member(function, "owner"), "objectPath"), owner);
    (void)ReadString(Member(function, "name"), name);
    if (owner != input_.asset) {
        return ExchangeRigNone;
    }

    for (uint32 index = 0; index < items_.Size(); ++index) {
        if (items_[index].name.ByteCount() == name.ByteCount() &&
            items_[index].name.StartsWith(name, StringComparison::IgnoreAsciiCase)) {
            return index;
        }
    }

    return ExchangeRigNone;
}

Result<bool> ExchangeRigFunctions::FindCallee(uint32 node, ExchangeRigCallee& out,
                                              StringView& reason) const noexcept {
    const JsonValue function = Member(input_.source.Nodes()[node].json, "function");
    StringView owner;
    StringView name;
    (void)ReadString(Member(Member(function, "owner"), "objectPath"), owner);
    (void)ReadString(Member(function, "name"), name);
    const bool isOwn = owner == input_.asset;
    const nodegraph::GraphDocument* document = isOwn ? &document_ : nullptr;
    if (!isOwn && input_.references != nullptr && input_.others != nullptr) {
        const AssetId* const found = input_.references->Find(owner);
        if (found != nullptr && !found->IsNull()) {
            out.rig = found->value;
            document = input_.others->Find(out.rig);
        }
    }

    if (document == nullptr) {
        reason = "the rig that has its function is not in this import";
        return Result<bool>::Success(false);
    }

    const auto id = FunctionId(name, allocator_);
    if (!id) {
        return Result<bool>::Failure(id.Error());
    }

    out.nodes = FindControlRigFunction(*document, id.Value(), input_.catalog);
    if (!out.nodes.isValid) {
        reason = "its function does not exist";
        return Result<bool>::Success(false);
    }

    const TypeSchema& schema = GeneratedType<ControlRigFunctionInputProperties>::Schema();
    const Span<const uint8> properties = out.nodes.input->properties.bytes.View();
    auto reader = OpenRigNodeProperties(schema, properties, allocator_);
    const auto isPure =
        reader ? reader.Value().ReadBool("isPure", false) : Result<bool>::Failure(reader.Error());
    const auto isPublic =
        isPure ? reader.Value().ReadBool("isPublic", false) : Result<bool>::Failure(isPure.Error());
    auto read = isPublic ? ReadControlRigFunctionPins(schema, properties, "inputs", out.inputs)
                         : Result<void>::Failure(isPublic.Error());
    if (read && out.nodes.output != nullptr) {
        read = ReadControlRigFunctionPins(
            GeneratedType<ControlRigFunctionOutputProperties>::Schema(),
            out.nodes.output->properties.bytes.View(), "outputs", out.outputs);
    }

    if (!read) {
        reason = "its function cannot be read";
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    out.isPure = isPure.Value();
    if (!isOwn && !isPublic.Value()) {
        reason = "its function is not public or some of its nodes are not imported";
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

void ExchangeRigFunctions::FindBroken(const ExchangeRigFailures& failures) noexcept {
    for (Item& item : items_) {
        item.isCalled = false;
        item.isBroken = false;
    }

    for (const ExchangeRigFailures::Item& failure : failures.Items()) {
        const uint32* const found = byGraph_.Find(input_.source.FunctionOf(failure.node));
        if (found != nullptr && input_.order.IsReached(failure.node)) {
            items_[*found].isBroken = true;
        }
    }

    // 부르기를 따라 퍼뜨린다. 한 번 돌 때마다 적어도 하나가 바뀐다.
    bool hasChanged = true;
    while (hasChanged) {
        hasChanged = false;
        for (uint32 node = 0; node < input_.source.Nodes().Size(); ++node) {
            const uint32 callee =
                input_.source.RootOf(node) != ExchangeRigNone && input_.order.IsReached(node)
                    ? OwnCallee(node)
                    : static_cast<uint32>(ExchangeRigNone);
            if (callee == ExchangeRigNone) {
                continue;
            }

            const uint32* const caller = byGraph_.Find(input_.source.FunctionOf(node));
            Item& called = items_[callee];
            if (!called.isCalled && (caller == nullptr || items_[*caller].isCalled)) {
                called.isCalled = true;
                hasChanged = true;
            }

            if (caller != nullptr && called.isBroken && !items_[*caller].isBroken) {
                items_[*caller].isBroken = true;
                hasChanged = true;
            }
        }
    }
}

void ExchangeRigFunctions::FindPrivate(Span<const uint32> uses) noexcept {
    for (Item& item : items_) {
        item.isPrivate = false;
    }

    for (const uint32 node : uses) {
        if (const uint32* const found = byGraph_.Find(input_.source.FunctionOf(node));
            found != nullptr) {
            items_[*found].isPrivate = true;
        }
    }

    // 부르는 함수도 그 변수가 필요하다.
    bool hasChanged = true;
    while (hasChanged) {
        hasChanged = false;
        for (uint32 node = 0; node < input_.source.Nodes().Size(); ++node) {
            const uint32* const caller = byGraph_.Find(input_.source.FunctionOf(node));
            if (caller == nullptr || items_[*caller].isPrivate || !input_.order.IsReached(node)) {
                continue;
            }

            const uint32 callee = OwnCallee(node);
            if (callee != ExchangeRigNone && items_[callee].isPrivate) {
                items_[*caller].isPrivate = true;
                hasChanged = true;
            }
        }
    }
}

Result<void> ExchangeRigFunctions::WarnAboutPrivate(ExchangeRigContext& context) const noexcept {
    for (const Item& item : items_) {
        if (!item.isPublic || item.isBroken || !item.isPrivate) {
            continue;
        }

        if (auto warned = context.WarnItem(
                exchange_rig_functions::Row::Graphs, item.name,
                "Rocks needs variables for this function that other rigs cannot give; the function "
                "is not public");
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// --- 함께 쓰는 변수 ---

bool ExchangeRigFunctions::UsesVariable(uint32 graph, StringView name) const noexcept {
    const Item* const item = ItemOf(graph);
    if (item == nullptr) {
        return false;
    }

    const ExchangeRigSourcePin* const pin =
        input_.source.FindPin(input_.source.Nodes()[item->entry], name);
    return pin != nullptr && pin->isOuterVariable;
}

uint32 ExchangeRigFunctions::VariableInto(uint32 pin) const noexcept {
    // 깨진 문서의 고리면 끝까지 찾지 못한다.
    for (usize step = 0; step < input_.source.Pins().Size(); ++step) {
        const Span<const uint32> links = input_.source.LinksInto(pin);
        if (links.IsEmpty() || !input_.source.Link(links[0]).to.path.IsEmpty()) {
            break;
        }

        const ExchangeRigPinPlace& from = input_.source.Link(links[0]).from;
        const ExchangeRigSourceNode& giver = input_.source.Nodes()[from.node];
        if (giver.kind == ExchangeRigNodeKind::Variable) {
            return giver.scope == ExchangeRigVariableScope::Rig ? from.node : ExchangeRigNone;
        }

        if (giver.kind != ExchangeRigNodeKind::Reroute) {
            break;
        }

        pin = from.pin;
    }

    return ExchangeRigNone;
}

Result<bool> ExchangeRigFunctions::AddChanges(uint32 node, StringView variable,
                                              Array<Change>& out) const noexcept {
    using namespace exchange_rig_functions;

    const uint32 callee = OwnCallee(node);
    for (const ExchangeRigSourcePin& pin : input_.source.PinsOf(input_.source.Nodes()[node])) {
        StringView path;
        if (pin.isOuterVariable) {
            (void)ReadString(Member(pin.json, "boundVariable"), path);
        }

        StringView root = path.IsEmpty() ? pin.name : path;
        StringView rest;
        const StringView whole = root;
        if (!whole.Split(".", root, rest)) {
            root = whole;
        }

        if (!pin.isOuterVariable || !IsSameName(root, variable)) {
            continue;
        }

        if (callee == ExchangeRigNone) {
            return Result<bool>::Success(true);
        }

        bool isKnown = false;
        for (const Change& change : out) {
            isKnown = isKnown || (change.item == callee && IsSameName(change.variable, pin.name));
        }

        if (isKnown) {
            continue;
        }

        if (auto kept = out.TryPushBack(Change{callee, pin.name}); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    return Result<bool>::Success(false);
}

bool ExchangeRigFunctions::WritesVariable(uint32 node, StringView variable) const noexcept {
    using namespace exchange_rig_functions;

    const ExchangeRigSourceNode& source = input_.source.Nodes()[node];
    if (source.kind == ExchangeRigNodeKind::Variable) {
        return !source.isGetter && source.scope == ExchangeRigVariableScope::Rig &&
               IsSameName(source.variable, variable);
    }

    if (source.kind == ExchangeRigNodeKind::Reroute) {
        return false;
    }

    // 입출력 핀은 이어진 변수를 고친다.
    for (uint32 pin = source.firstPin; pin < source.firstPin + source.pinCount; ++pin) {
        const ExchangeRigSourcePin& target = input_.source.Pins()[pin];
        const uint32 giver = target.direction == ExchangeRigPinDirection::IO && !target.isExecute
                                 ? VariableInto(pin)
                                 : static_cast<uint32>(ExchangeRigNone);
        if (giver != ExchangeRigNone &&
            IsSameName(input_.source.Nodes()[giver].variable, variable)) {
            return true;
        }
    }

    return false;
}

Result<bool> ExchangeRigFunctions::MayChangeInput(uint32 pin) const noexcept {
    const uint32 giver = VariableInto(pin);
    if (giver == ExchangeRigNone) {
        return Result<bool>::Success(false);
    }

    Array<Change> changes(allocator_);
    auto isChanged =
        AddChanges(input_.source.NodeOf(pin), input_.source.Nodes()[giver].variable, changes);
    for (usize next = 0; next < changes.Size() && isChanged && !isChanged.Value(); ++next) {
        const Change change = changes[next];
        for (uint32 node = 0; node < input_.source.Nodes().Size(); ++node) {
            if (input_.source.FunctionOf(node) != items_[change.item].graph ||
                !input_.order.IsReached(node)) {
                continue;
            }

            if (WritesVariable(node, change.variable)) {
                return Result<bool>::Success(true);
            }

            if (input_.source.Nodes()[node].kind == ExchangeRigNodeKind::FunctionReference) {
                isChanged = AddChanges(node, change.variable, changes);
            }

            if (!isChanged || isChanged.Value()) {
                break;
            }
        }
    }

    return isChanged;
}

bool ExchangeRigFunctions::IsNeeded(uint32 node) const noexcept {
    if (!input_.order.IsReached(node)) {
        return false;
    }

    const Item* const item = ItemOf(input_.source.FunctionOf(node));
    return item == nullptr || item->isCalled;
}

} // namespace rocks::exchange_detail
