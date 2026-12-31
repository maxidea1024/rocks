#include "SoundGraphCompilation.h"

#include <ContentHashing/DeriveGuid.h>

// SoundGraph 컴파일 — 빌더 노드·값 출처·연결(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph::compile {

namespace {

// 노드 키의 DeriveGuid 도메인이다(3.60b절).
constexpr StringView NodeKeyDomain = "Rocks.SoundGraph.NodeKey.v1";
// 변수가 만든 노드(store·delayed) 키의 도메인이다.
constexpr StringView VariableKeyDomain = "Rocks.SoundGraph.VariableKey.v1";

Span<const uint8> TextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 노드 키다: 문서 노드 id(Patch 사본의 id는 호출 사슬을 담는다), 그 노드가 만든 런타임 노드 순번,
// 문서 종류, 속성 byte. 속성을 접으므로 가리키는 버스·주소·시계가 바뀌면 키도 바뀌고, 다른 노드를
// 더해 프로그램 테이블 번호만 밀리면 그대로다. 변환·변수 노드는 문서 속성에 없는 값 타입을 설정에
// 두므로 설정도 접는다(테이블 번호가 없다).
Guid NodeKeyOf(const CompileNode& node, StringView runtimeId, const SoundNodeSettings& settings,
               uint32 ordinal) noexcept {
    const GuidByteArray id = GuidBytes(node.node->id);
    const GuidByteArray position = GuidBytes(Guid{0, ordinal});

    const bool generated = node.document->runtimeId != runtimeId;
    const Span<const uint8> types =
        generated ? Span<const uint8>(reinterpret_cast<const uint8*>(settings.ints),
                                      sizeof(settings.ints))
                  : Span<const uint8>();
    const Span<const uint8> parts[] = {id.View(),
                                       position.View(),
                                       TextBytes(node.document->type),
                                       TextBytes(runtimeId),
                                       node.node->properties.bytes.View(),
                                       types};
    return DeriveGuid(NodeKeyDomain, parts);
}

} // namespace

Result<void> SoundGraphCompilation::AddGraphInput(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    const SoundDocumentNodeType& document = *node.document;
    if (document.role == SoundDocumentRole::OnPlay) {
        node.graphInput = SoundGraphOnPlayInput;
        return Result<void>::Success();
    }

    if (document.role == SoundDocumentRole::StartTime) {
        node.graphInput = SoundGraphStartTimeInput;
        return Result<void>::Success();
    }

    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundGraphInputProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The graph input properties cannot be read");
    }

    auto name = reader.Value().ReadText("name");
    SoundValue value;
    auto read = ReadValueFields(reader.Value(), document.valueType, index, Name(), value);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Reported) {
        return Result<void>::Success();
    }

    if (!name || read.Value() == ValueRead::Invalid) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The graph input properties cannot be read");
    }

    if (name.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyInputName, index, Name(),
                      "The graph input has no name");
    }

    auto added = builder_.AddInput(name.Value(), document.valueType, value);
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.graphInput = added.Value();
    return Result<void>::Success();
}

Result<uint32> SoundGraphCompilation::AddBuilderNode(StringView runtimeId,
                                                     const SoundNodeSettings& settings,
                                                     uint32 origin, const Guid* key) noexcept {
    auto added = builder_.AddNode(runtimeId, settings);
    if (!added) {
        if (added.Error() == ErrorCode::OutOfMemory) {
            return Result<uint32>::Failure(added.Error());
        }

        auto reported = ReportBuilderError(origin);
        return reported ? Result<uint32>::Success(NoSoundSlot)
                        : Result<uint32>::Failure(reported.Error());
    }

    if (!builderOrigins_.TryPushBack(origin)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    if (input_.keepNodeKeys && origin < nodes_.Size()) {
        if (builderOrdinals_.IsEmpty() && !builderOrdinals_.TryResize(nodes_.Size())) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        const Guid nodeKey = key != nullptr ? *key
                                            : NodeKeyOf(nodes_[origin], runtimeId, settings,
                                                        builderOrdinals_[origin]++);
        if (auto keyed = builder_.SetNodeKey(added.Value(), nodeKey); !keyed) {
            return Result<uint32>::Failure(keyed.Error());
        }
    }

    return added;
}

Result<void> SoundGraphCompilation::AddRuntimeNode(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    // 남은 Send·Receive만 주소 테이블에 넣는다(3.57.44절 f7b).
    if (node.document->properties == SoundDocumentProperties::Transmit) {
        if (auto read = ReadTransmitAddress(index); !read) {
            return read;
        }
    }

    // 모듈레이션 노드의 에셋 id를 칸 번호로 바꾼다(3.57.44절 f7c).
    if (node.document->properties == SoundDocumentProperties::Modulator ||
        node.document->properties == SoundDocumentProperties::MixModulators) {
        if (auto read = ReadModulation(index); !read) {
            return read;
        }
    }

    // 신호 버스 노드의 에셋 id를 칸 번호로 바꾼다(3.57.44절 f7d).
    if (node.document->properties == SoundDocumentProperties::SignalBus) {
        if (auto read = ReadSignalBus(index); !read) {
            return read;
        }
    }

    // BeatClock 노드의 시계 이름을 프로그램 이름 테이블 번호로 바꾼다(3.57.44절 f7e).
    if (node.document->properties == SoundDocumentProperties::BeatClock) {
        if (auto read = ReadBeatClock(index); !read) {
            return read;
        }
    }

    auto added = AddBuilderNode(node.document->runtimeId, node.settings, index);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    node.builderNode = added.Value();
    // 같은 원래 노드의 사본끼리 공유 칸을 묶는다(3.57.46절 f9b1 — 같은 종류·설정이라 실패하지
    // 않는다, 실패하면 빌더 오류로 진단한다).
    const Guid key = node.builderNode != NoSoundSlot ? SharedKeyOf(index) : Guid{};
    if (key != Guid{}) {
        if (auto keyed = builder_.SetSharedKey(node.builderNode, key); !keyed) {
            return keyed.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(ErrorCode::OutOfMemory)
                       : ReportBuilderError(index);
        }
    }

    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::FindOutputPin(uint32 index, Name pin, uint32& outPin,
                                                  SoundPinType& outType) const noexcept {
    const CompileNode& node = nodes_[index];
    SoundNodeLayout layout;
    if (!node.runtime->describe(node.settings, layout)) {
        return Result<bool>::Success(false);
    }

    for (uint32 output = 0; output < layout.outputCount; ++output) {
        auto key = PinKey(layout.outputs[output].name);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (key.Value() == pin) {
            outPin = output;
            outType = layout.outputs[output].type;
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 출처 노드 핀의 값 출처다(false = 앞에서 진단한 노드거나 지금 진단함). 변수 Get은 그 변수의 이
// 블록 값 출처(Set 입력의 출처·Set 기본값·처음 값)로 바뀐다.
Result<bool> SoundGraphCompilation::SourceOf(const PinSource& source, ValueSource& out) noexcept {
    const CompileNode& from = nodes_[source.node];
    if (from.document == nullptr) {
        return Result<bool>::Success(false);
    }

    // Patch 경계: 호출 노드 출력·Patch 입력 노드(3.57.46절 — 변수 Get과 같은 별칭 해석).
    if (from.call != NoCompileNode) {
        return ResolveCallOutput(source.node, source.pin, out);
    }

    if (IsPatchInput(source.node)) {
        return ResolvePatchInput(source.node, source.pin, out);
    }

    if (from.document->role == SoundDocumentRole::VariableGet) {
        if (from.variable == NoSoundSlot) {
            return Result<bool>::Success(false);
        }

        auto key = PinKey(SoundVariableValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        auto resolved = ResolveVariable(from.variable);
        if (!resolved || !resolved.Value()) {
            return resolved;
        }

        out = variables_[from.variable].source;
        return Result<bool>::Success(true);
    }

    if (from.document->role == SoundDocumentRole::Constant) {
        if (!from.literalReady) {
            return Result<bool>::Success(false);
        }

        auto key = PinKey(SoundConstantValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        out = ValueSource{};
        out.type = from.document->valueType;
        out.value = from.literal;
        return Result<bool>::Success(true);
    }

    if (from.graphInput != NoSoundSlot) {
        auto key = PinKey(InterfacePinName(*from.document));
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        out = ValueSource{};
        out.kind = ValueSourceKind::Input;
        out.type = InterfaceType(*from.document);
        out.graphInput = from.graphInput;
        return Result<bool>::Success(true);
    }

    if (from.builderNode == NoSoundSlot) {
        // 앞 단계에서 진단한 노드다(모르는 종류·설정 오류).
        return Result<bool>::Success(false);
    }

    uint32 pin = 0;
    SoundPinType type = SoundPinType::Float;
    auto found = FindOutputPin(source.node, source.pin, pin, type);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                source.pin, "An edge starts at a pin the node no longer has"));
    }

    out = ValueSource{};
    out.kind = ValueSourceKind::Node;
    out.type = type;
    out.builderNode = from.builderNode;
    out.pin = pin;
    return Result<bool>::Success(true);
}

// 변수의 이 블록 값 출처를 정한다(한 번 — UE Get은 Set의 Value 입력을 그대로 가리킨다). Set 입력이
// 다른 타입이면 변환 노드를 하나 넣는다(Set 값은 변수 타입이다). Set이 자기 변수 Get에 닿으면
// 순환이다(되먹임은 Get Delayed로).
Result<bool> SoundGraphCompilation::ResolveVariable(uint32 index) noexcept {
    CompileVariable& variable = variables_[index];
    switch (variable.resolve) {
    case VariableResolve::Resolved:
        return Result<bool>::Success(true);
    case VariableResolve::Failed:
        return Result<bool>::Success(false);
    case VariableResolve::Resolving:
        // ReportCycles가 먼저 찾는다. 놓친 고리에서 끝없이 돌지 않게 막는 방어다.
        variable.resolve = VariableResolve::Failed;
        return Diagnosed(Report(SoundGraphDiagnosticCode::Cycle, variable.setNode, Name(),
                                BuildDiagnosticMessage(SoundGraphBuildCode::Cycle)));
    case VariableResolve::Pending:
        break;
    }

    variable.resolve = VariableResolve::Resolving;
    ValueSource source;
    source.type = variable.type;
    source.value = variable.initial;
    bool ok = true;
    if (variable.setNode != NoCompileNode) {
        auto key = PinKey(SoundVariableValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(variable.setNode, key.Value());
        const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
        if (traced.node != NoCompileNode) {
            auto found = SourceOf(traced, source);
            if (!found) {
                return found;
            }

            ok = found.Value();
            if (ok && source.type != variable.type) {
                auto converted =
                    ConvertSource(variable.setNode, key.Value(), source, variable.type);
                if (!converted) {
                    return converted;
                }

                ok = converted.Value();
            }
        } else {
            SoundValue value;
            auto read = ReadPinDefault(variable.setNode, key.Value(), variable.type, value);
            if (!read) {
                return read;
            }

            source.value = read.Value() ? value : source.value;
        }
    }

    // 안쪽 순환 진단이 Failed로 바꿨을 수 있다.
    ok = ok && variable.resolve == VariableResolve::Resolving;
    variable.source = source;
    variable.resolve = ok ? VariableResolve::Resolved : VariableResolve::Failed;
    return Result<bool>::Success(ok);
}

// source를 to 타입으로 바꾸는 변환 노드를 넣는다(UE 자동 변환 노드). 변환이 없으면 TypeMismatch다.
Result<bool> SoundGraphCompilation::ConvertSource(uint32 origin, Name pin, ValueSource& source,
                                                  SoundPinType to) noexcept {
    if (!IsSoundConvertible(source.type, to)) {
        return Diagnosed(Report(SoundGraphDiagnosticCode::TypeMismatch, origin, pin,
                                "The pin types differ and no conversion exists"));
    }

    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(source.type);
    settings.ints[1] = static_cast<int32>(to);
    auto converter = AddBuilderNode(SoundConvertRuntimeId, settings, origin);
    if (!converter) {
        return Result<bool>::Failure(converter.Error());
    }

    if (converter.Value() == NoSoundSlot) {
        return Result<bool>::Success(false);
    }

    if (auto fed = FeedSource(origin, source, converter.Value(), 0); !fed) {
        return Result<bool>::Failure(fed.Error());
    }

    source = ValueSource{};
    source.kind = ValueSourceKind::Node;
    source.type = to;
    source.builderNode = converter.Value();
    return Result<bool>::Success(true);
}

// 같은 타입의 출처를 빌더 입력에 잇는다(Literal은 기본값 — Audio·Trigger는 잇지 않아 무음·trigger
// 없음이다).
Result<void> SoundGraphCompilation::FeedSource(uint32 origin, const ValueSource& source,
                                               uint32 toNode, uint32 toPin) noexcept {
    Result<void> fed = Result<void>::Success();
    switch (source.kind) {
    case ValueSourceKind::Node:
        fed = builder_.Connect(source.builderNode, source.pin, toNode, toPin);
        break;
    case ValueSourceKind::Input:
        fed = builder_.ConnectInput(source.graphInput, toNode, toPin);
        break;
    case ValueSourceKind::Literal:
        if (HasLiteralValue(source.type)) {
            fed = builder_.SetDefault(toNode, toPin, source.value);
        }

        break;
    }

    if (!fed) {
        return fed.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(fed.Error())
                                                     : ReportBuilderError(origin);
    }

    return Result<void>::Success();
}

// 그래프 출력은 노드 출력만 잇는다. 그래프 입력이나 고정 값이면 값을 그대로 내는 노드를 사이에
// 넣는다. 거짓이면 진단했다.
Result<bool> SoundGraphCompilation::PassThroughNode(uint32 origin, ValueSource& source) noexcept {
    if (source.kind == ValueSourceKind::Node) {
        return Result<bool>::Success(true);
    }

    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(source.type);
    auto store = AddBuilderNode(SoundVariableStoreRuntimeId, settings, origin);
    if (!store || store.Value() == NoSoundSlot) {
        return store ? Result<bool>::Success(false) : Result<bool>::Failure(store.Error());
    }

    if (auto fed = FeedSource(origin, source, store.Value(), 0); !fed) {
        return Result<bool>::Failure(fed.Error());
    }

    const SoundPinType type = source.type;
    source = ValueSource{};
    source.kind = ValueSourceKind::Node;
    source.type = type;
    source.builderNode = store.Value();
    return Result<bool>::Success(true);
}

Result<void> SoundGraphCompilation::ConnectResolved(uint32 origin, Name pin,
                                                    const ValueSource& source, uint32 toNode,
                                                    uint32 toPin, SoundPinType toType) noexcept {
    ValueSource fed = source;
    if (fed.type != toType) {
        auto converted = ConvertSource(origin, pin, fed, toType);
        if (!converted) {
            return Result<void>::Failure(converted.Error());
        }

        if (!converted.Value()) {
            return Result<void>::Success();
        }
    }

    return FeedSource(origin, fed, toNode, toPin);
}

Result<void> SoundGraphCompilation::ConnectPin(uint32 index, const nodegraph::GraphEdge& edge,
                                               uint32 toNode, uint32 toPin,
                                               SoundPinType toType) noexcept {
    const PinSource traced = Trace(edge);
    if (traced.node == NoCompileNode) {
        // 들어오는 간선이 없는 Reroute 사슬 — 연결 없음이다.
        return Result<void>::Success();
    }

    ValueSource source;
    auto found = SourceOf(traced, source);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    return ConnectResolved(index, edge.toPin, source, toNode, toPin, toType);
}

// 변수가 만드는 노드다. 키는 변수(범위·이름·타입)에서 만든다 — 같은 변수의 Get Delayed를 하나
// 지우거나 순서를 바꿔도 직전 블록 값이 이어진다.
Result<uint32> SoundGraphCompilation::AddVariableNode(StringView runtimeId,
                                                      const CompileVariable& variable,
                                                      uint32 origin) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(variable.type);
    if (!input_.keepNodeKeys) {
        return AddBuilderNode(runtimeId, settings, origin);
    }

    auto name = input_.names.Acquire(variable.name);
    if (!name) {
        return Result<uint32>::Failure(name.Error());
    }

    // Patch 사본의 변수는 호출마다 다르다(호출 노드의 id는 호출 사슬을 담는다).
    const Guid scope = variable.scope != NoCompileNode ? calls_[variable.scope].id : Guid{};
    const GuidByteArray scopeBytes = GuidBytes(scope);
    const Span<const uint8> parts[] = {
        scopeBytes.View(), TextBytes(name.Value().View()), TextBytes(runtimeId),
        Span<const uint8>(reinterpret_cast<const uint8*>(settings.ints), sizeof(settings.ints))};
    const Guid key = DeriveGuid(VariableKeyDomain, parts);
    return AddBuilderNode(runtimeId, settings, origin, &key);
}

// Get Delayed가 쓰는 변수의 store·delayed 짝을 만든다(변수마다 한 번 — 같은 변수의 Get Delayed는
// 한 delayed 노드를 함께 쓴다).
Result<void> SoundGraphCompilation::AddVariableDelayed(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    if (node.variable == NoSoundSlot || node.runtime == nullptr) {
        return Result<void>::Success();
    }

    CompileVariable& variable = variables_[node.variable];
    if (variable.delayedNode == NoSoundSlot) {
        auto store = AddVariableNode(SoundVariableStoreRuntimeId, variable, index);
        if (!store) {
            return Result<void>::Failure(store.Error());
        }

        auto delayed = AddVariableNode(SoundVariableDelayedRuntimeId, variable, index);
        if (!delayed) {
            return Result<void>::Failure(delayed.Error());
        }

        if (store.Value() == NoSoundSlot || delayed.Value() == NoSoundSlot) {
            return Result<void>::Success();
        }

        variable.storeNode = store.Value();
        variable.delayedNode = delayed.Value();
        variable.delayedOrigin = index;
    }

    node.builderNode = variable.delayedNode;
    return Result<void>::Success();
}

// store 입력 ← 변수의 이 블록 값, delayed Initial ← 처음 값, delayed Stored ← store(지연 연결 —
// delayed가 먼저 돌아 직전 블록 값을 읽는다).
Result<void> SoundGraphCompilation::ConnectVariables() noexcept {
    auto key = PinKey(SoundVariableValuePinName);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    for (uint32 index = 0; index < variables_.Size(); ++index) {
        if (variables_[index].delayedNode == NoSoundSlot) {
            continue;
        }

        auto resolved = ResolveVariable(index);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        if (!resolved.Value()) {
            continue;
        }

        const CompileVariable& variable = variables_[index];
        const uint32 origin =
            variable.setNode != NoCompileNode ? variable.setNode : variable.delayedOrigin;
        if (auto stored = ConnectResolved(origin, key.Value(), variable.source, variable.storeNode,
                                          0, variable.type);
            !stored) {
            return stored;
        }

        ValueSource initial;
        initial.type = variable.type;
        initial.value = variable.initial;
        if (auto fed = FeedSource(variable.delayedOrigin, initial, variable.delayedNode, 0); !fed) {
            return fed;
        }

        auto linked = builder_.ConnectDelayed(variable.storeNode, 0, variable.delayedNode, 1);
        if (!linked) {
            return linked.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(linked.Error())
                       : ReportBuilderError(variable.delayedOrigin);
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::CheckRetainedEdges(uint32 index,
                                                       const SoundNodeLayout& layout) noexcept {
    const CompileNode& node = nodes_[index];
    for (uint32 edge = 0; edge < node.edgeCount; ++edge) {
        const Name pin = incoming_[node.firstEdge + edge]->toPin;
        bool current = false;
        for (uint32 input = 0; input < layout.inputCount && !current; ++input) {
            auto key = PinKey(layout.inputs[input].name);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            current = key.Value() == pin;
        }

        if (!current) {
            if (auto reported = Report(SoundGraphDiagnosticCode::RetainedPinConnected, index, pin,
                                       "An edge ends at a pin the node no longer has");
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ApplyDefault(uint32 index, uint32 pin, Name key,
                                                 SoundPinType type) noexcept {
    SoundValue value;
    auto read = ReadPinDefault(index, key, type, value);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value()) {
        return Result<void>::Success();
    }

    auto set = builder_.SetDefault(nodes_[index].builderNode, pin, value);
    if (!set) {
        return set.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(set.Error())
                                                     : ReportBuilderError(index);
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ConnectRuntimeNode(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    SoundNodeLayout layout;
    if (!node.runtime->describe(node.settings, layout)) {
        return Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                      "The runtime node rejected its settings");
    }

    if (auto retained = CheckRetainedEdges(index, layout); !retained) {
        return retained;
    }

    for (uint32 pin = 0; pin < layout.inputCount; ++pin) {
        auto key = PinKey(layout.inputs[pin].name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
        const bool traced = edge != nullptr && Trace(*edge).node != NoCompileNode;
        auto done = traced
                        ? ConnectPin(index, *edge, node.builderNode, pin, layout.inputs[pin].type)
                        : ApplyDefault(index, pin, key.Value(), layout.inputs[pin].type);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ConnectOutput(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    if (auto format = builder_.SetOutputFormat(node.document->format); !format) {
        return format.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(format.Error())
                                                        : ReportBuilderError(index);
    }

    const uint32 channels = audio::ChannelCount(node.document->format);
    for (uint32 pin = 0; pin <= channels; ++pin) {
        const bool finished = pin == channels;
        auto key = PinKey(finished ? SoundOutputFinishedPinName : SoundOutputChannelPinNames[pin]);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
        const PinSource source = edge != nullptr ? Trace(*edge) : PinSource{};
        if (source.node == NoCompileNode) {
            // 연결 없는 채널은 무음이다. OnFinished도 선택이다.
            continue;
        }

        ValueSource from;
        auto found = SourceOf(source, from);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        const SoundPinType expected = finished ? SoundPinType::Trigger : SoundPinType::Audio;
        Result<void> linked = Result<void>::Success();
        if (from.type != expected) {
            linked = Report(SoundGraphDiagnosticCode::TypeMismatch, index, key.Value(),
                            "The graph output pin takes a different type");
        } else {
            auto passed = PassThroughNode(index, from);
            if (!passed) {
                return Result<void>::Failure(passed.Error());
            }

            if (!passed.Value()) {
                continue;
            }

            linked = finished ? builder_.ConnectFinished(from.builderNode, from.pin)
                              : builder_.ConnectOutput(pin, from.builderNode, from.pin);
            if (!linked && linked.Error() != ErrorCode::OutOfMemory) {
                linked = ReportBuilderError(index);
            }
        }

        if (!linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

// 값 출력 노드(이름 — SoundGraphOutputProperties)를 빌더 값 출력으로 더하고 Value 핀 출처를 잇는다
// (3.57.44절 f7a1).
Result<void> SoundGraphCompilation::ConnectValueOutput(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundGraphOutputProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The graph value output properties cannot be read");
    }

    auto name = reader.Value().ReadText("name");
    if (!name) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The graph value output properties cannot be read");
    }

    if (name.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyOutputName, index, Name(),
                      "The graph value output has no name");
    }

    auto key = PinKey(SoundValueOutputPinName);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
    const PinSource source = edge != nullptr ? Trace(*edge) : PinSource{};
    if (source.node == NoCompileNode) {
        return Report(SoundGraphDiagnosticCode::UnconnectedValueOutput, index, key.Value(),
                      "The graph value output has no source");
    }

    ValueSource from;
    auto found = SourceOf(source, from);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    if (from.type != node.document->valueType) {
        return Report(SoundGraphDiagnosticCode::TypeMismatch, index, key.Value(),
                      "The graph value output takes a different type");
    }

    auto passed = PassThroughNode(index, from);
    if (!passed || !passed.Value()) {
        return passed ? Result<void>::Success() : Result<void>::Failure(passed.Error());
    }

    auto added = builder_.AddValueOutput(name.Value(), node.document->valueType);
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    auto linked = builder_.ConnectValueOutput(added.Value(), from.builderNode, from.pin);
    if (!linked) {
        return linked.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(linked.Error())
                                                        : ReportBuilderError(index);
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph::compile
