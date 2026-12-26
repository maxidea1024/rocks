#pragma once

#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeIrText.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>
#include <PlumeCompiler/PlumeSpawnLink.h>
#include <PlumeCompiler/PlumeStageEmitter.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <PlumeSchema/PlumeSchemaModule.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <stdio.h>

// PU4b 그래프 앞단 시험 환경이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.6절). Plume
// schema를 등록한 등록표, 주 그래프 하나인 단계 문서 조립 도움 함수(노드·간선·핀 값·비활성), 컴파일
// 요청과 결과 실행(입자 열·uniform 이름으로 채우고 읽는다). 준비 실패는 platform::Fatal로 알린다.
namespace rocks::plume_compiler_test {

// optimize 참 결과와 거짓 결과가 같은 실행 값인지 본다(아래 ScriptRun 뒤에 정의).
inline void CheckOptimizedSame(PlumeScriptCompileRequest request,
                               const PlumeCompiledScript& optimized) noexcept;

inline constexpr ContextId ScriptRegistryContext{0x504c554d45435054ull, 1};
inline constexpr Guid ScriptMainGraphId{0x504c554d45435047ull, 1};
inline constexpr uint64 ScriptNodeIdHigh = 0x504c554d4543504eull;

// 핀 목록 속성 원소 하나다(이름·타입 이름·static).
struct ScriptPin {
    StringView name;
    StringView type;
    bool isStatic = false;
};

// 타입 등록 Registry·NamePool·노드 등록표·catalog다(멤버 선언 순서가 수명 순서).
struct ScriptEnv {
    ScriptEnv() noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          namesReady(names.Initialize().IsOk()),
          objects(allocator, types, ScriptRegistryContext, Options()), registry(allocator, names),
          catalog(allocator) {
        Need(namesReady && RegisterPlumeEngineTypes().IsOk() &&
                 RegisterPlumeSchemaTypes(modules).IsOk() && registry.Initialize().IsOk() &&
                 catalog.Register(registry, ModuleLease()).IsOk(),
             "Plume script test environment did not start");
    }

    ~ScriptEnv() {
        // 해제 결과는 시험 대상(남은 객체·등록)이라 판정으로 보고한다(06.12.13절 공용 fixture).
        Expect(catalog.Unregister(registry).IsOk(), "Plume script test catalog did not unregister",
               __FILE__, __LINE__);
        Expect(static_cast<bool>(objects.Shutdown(objects.OwnerAccess())),
               "Plume script test objects did not shut down", __FILE__, __LINE__);
        Expect(modules.Unregister().IsOk(), "Plume script test types did not unregister", __FILE__,
               __LINE__);
    }

    RegistryOptions Options() noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        Need(static_cast<bool>(name), "Plume script test name was not interned");
        return name.Value();
    }

    template <class S>
    Array<uint8> Save(const S& value) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        Need(static_cast<bool>(lease), "Plume script test type is not registered");
        auto saved =
            SaveStructRecord(allocator, objects, objects.OwnerAccess(), lease.Value(), &value);
        Need(static_cast<bool>(saved), "Plume script test properties were not saved");
        return Move(saved.Value());
    }

    PlumeGraphPin Pin(const ScriptPin& spec) noexcept {
        PlumeGraphPin pin;
        pin.name = Intern(spec.name);
        pin.type = Intern(spec.type);
        pin.isStatic = spec.isStatic;
        return pin;
    }

    void Pins(Array<PlumeGraphPin>& out, std::initializer_list<ScriptPin> specs) noexcept {
        for (const ScriptPin& spec : specs) {
            Need(static_cast<bool>(out.TryPushBack(Pin(spec))), "pin list failed");
        }
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool namesReady = false;
    ObjectRegistry objects;
    nodegraph::NodeTypeRegistry registry;
    PlumeSchemaCatalog catalog;
};

// 값 byte 도움 함수다(매개변수 저장소 형식).
inline Array<uint8> FloatBytes(std::initializer_list<float> values) noexcept {
    Array<uint8> bytes(TestAllocator());
    for (const float value : values) {
        const uint8* raw = reinterpret_cast<const uint8*>(&value);
        Need(static_cast<bool>(bytes.TryAppend(Span<const uint8>(raw, sizeof(value)))),
             "bytes failed");
    }

    return bytes;
}

inline Array<uint8> IntBytes(std::initializer_list<int32> values) noexcept {
    Array<uint8> bytes(TestAllocator());
    for (const int32 value : values) {
        const uint8* raw = reinterpret_cast<const uint8*>(&value);
        Need(static_cast<bool>(bytes.TryAppend(Span<const uint8>(raw, sizeof(value)))),
             "bytes failed");
    }

    return bytes;
}

// 주 그래프 하나인 단계 문서다.
struct ScriptDoc {
    explicit ScriptDoc(ScriptEnv& environment) noexcept
        : env(environment), document(environment.allocator) {
        document.domain = env.Intern(PlumeSchemaDomainName);
        document.mainGraph = ScriptMainGraphId;
        nodegraph::Graph graph(env.allocator);
        graph.id = ScriptMainGraphId;
        Need(static_cast<bool>(document.graphs.TryPushBack(Move(graph))), "graph failed");
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    Guid Add(PlumeNodeKind kind, const Array<uint8>& properties) noexcept {
        const Guid id{ScriptNodeIdHigh, ++nextId};
        nodegraph::GraphNode node(env.allocator);
        node.id = id;
        node.type = env.Intern(PlumeNodeTypeName(kind));
        node.typeSchemaVersion = 1;
        Need(node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                 Main().nodes.TryPushBack(Move(node)).IsOk(),
             "node failed");
        return id;
    }

    template <class S>
    Guid Add(PlumeNodeKind kind, const S& properties) noexcept {
        return Add(kind, env.Save(properties));
    }

    Guid AddReroute() noexcept {
        const Guid id{ScriptNodeIdHigh, ++nextId};
        nodegraph::GraphNode node(env.allocator);
        node.id = id;
        node.type = env.registry.RerouteType();
        node.typeSchemaVersion = nodegraph::RerouteSchemaVersion;
        Need(Main().nodes.TryPushBack(Move(node)).IsOk(), "reroute failed");
        return id;
    }

    Guid Output(PlumeScriptRole role, Guid stageId = Guid()) noexcept {
        PlumeOutputNodeProperties properties(env.allocator);
        properties.role = role;
        properties.stageId = stageId;
        return Add(PlumeNodeKind::Output, properties);
    }

    Guid MapGet(std::initializer_list<ScriptPin> outputs) noexcept {
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.outputs, outputs);
        return Add(PlumeNodeKind::MapGet, properties);
    }

    Guid MapSet(std::initializer_list<ScriptPin> inputs) noexcept {
        PlumePinListProperties properties(env.allocator);
        env.Pins(properties.inputs, inputs);
        return Add(PlumeNodeKind::MapSet, properties);
    }

    Guid Input(StringView name, StringView type, PlumeInputUsage usage, bool isStatic = false,
               const Array<uint8>* defaultValue = nullptr) noexcept {
        PlumeInputNodeProperties properties(env.allocator);
        properties.name = env.Intern(name);
        properties.type = env.Intern(type);
        properties.isStatic = isStatic;
        properties.usage = usage;
        if (defaultValue != nullptr) {
            Need(properties.defaultValue.TryAppend(defaultValue->View()).IsOk(), "default failed");
        }

        return Add(PlumeNodeKind::Input, properties);
    }

    // 이벤트 쓰기·읽기 노드다(eventType·payload 핀 — PU5g2, 08.21.3절).
    Guid Event(PlumeNodeKind kind, StringView eventType,
               std::initializer_list<ScriptPin> variables) noexcept {
        PlumeEventNodeProperties properties(env.allocator);
        properties.eventType = env.Intern(eventType);
        env.Pins(properties.variables, variables);
        return Add(kind, properties);
    }

    Guid Op(StringView name) noexcept {
        PlumeOpNodeProperties properties(env.allocator);
        properties.op = env.Intern(name);
        return Add(PlumeNodeKind::Op, properties);
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.Intern(fromPin);
        edge.toNode = to;
        edge.toPin = env.Intern(toPin);
        Need(Main().edges.TryPushBack(edge).IsOk(), "edge failed");
    }

    nodegraph::GraphNode& Find(Guid id) noexcept {
        for (nodegraph::GraphNode& node : Main().nodes) {
            if (node.id == id) {
                return node;
            }
        }

        platform::Fatal("Plume script test node is missing");
        return Main().nodes[0];
    }

    // 입력 핀 값(PlumePinValue Record)을 둔다.
    void SetValue(Guid node, StringView pin, const Array<uint8>& bytes) noexcept {
        PlumePinValue value(env.allocator);
        Need(value.value.TryAppend(bytes.View()).IsOk(), "pin value failed");
        nodegraph::PinValueEntry entry(env.allocator);
        entry.pin = env.Intern(pin);
        Need(entry.value.bytes.TryAppend(env.Save(value).View()).IsOk() &&
                 Find(node).inputDefaults.TryPushBack(Move(entry)).IsOk(),
             "pin value entry failed");
    }

    // 입력 핀 값 자리에 PlumePinValue Record가 아닌 byte를 둔다(읽기 실패 시험).
    void SetRawValue(Guid node, StringView pin, std::initializer_list<uint8> bytes) noexcept {
        nodegraph::PinValueEntry entry(env.allocator);
        entry.pin = env.Intern(pin);
        for (const uint8 value : bytes) {
            Need(entry.value.bytes.TryPushBack(value).IsOk(), "raw pin value failed");
        }

        Need(Find(node).inputDefaults.TryPushBack(Move(entry)).IsOk(), "raw pin value failed");
    }

    void Disable(Guid node) noexcept {
        Find(node).enableState = nodegraph::NodeEnableState::Disabled;
    }

    // 정규 순서로 정렬한다(다른 요청이 이 문서를 가리키기 전 — 이미터 그래프).
    void Canonicalize() noexcept {
        Need(static_cast<bool>(
                 nodegraph::CanonicalizeGraphDocument(document, nullptr, env.names, env.allocator)),
             "document was not canonicalized");
    }

    // 정규 순서로 정렬하고 컴파일한다.
    PlumeCompiledScript Compile(Guid output, PlumeScriptRole role,
                                Span<const PlumeScriptAttribute> attributes = {},
                                Span<const PlumeStaticValue> statics = {},
                                PlumeSimTarget target = PlumeSimTarget::Cpu) noexcept {
        Canonicalize();
        PlumeScriptCompileRequest request{document, env.registry};
        request.outputNode = output;
        request.role = role;
        request.target = target;
        request.attributes = attributes;
        request.discardedAttributes = discardedAttributes;
        request.staticValues = statics;
        request.scripts = scripts;
        request.emitterName = emitterName;
        request.emitters = emitters;
        request.localSpace = localSpace;
        request.determinism = determinism;
        request.interpolatedSpawn = interpolatedSpawn;
        request.spawnLink = spawnLink;
        request.rapidIteration = rapidIteration;
        request.rapidIterationValues = rapidIterationValues;
        request.optimize = optimize;
        request.deferMissingAttributes = deferMissingAttributes;
        request.missingDefaults = missingDefaults;
        request.spawnWrittenAttributes = spawnWrittenAttributes;
        request.variables = variables;
        request.eventSpawn = eventSpawn;
        request.updateInitialValues = updateInitialValues;
        request.eventName = eventName;
        auto compiled = CompilePlumeScript(request);
        Need(static_cast<bool>(compiled), "CompilePlumeScript failed");
        if (optimize) {
            CheckOptimizedSame(request, compiled.Value());
        }

        return Move(compiled.Value());
    }

    ScriptEnv& env;
    nodegraph::GraphDocument document;
    uint64 nextId = 0;
    // 호출 대상 해석기다(PU4c — 없으면 호출은 ScriptNotFound).
    const PlumeScriptResolver* scripts = nullptr;
    // 즉시 상수 요청 값이다(PU4c2 — 6.12.7절 요청 더함).
    StringView emitterName;
    bool rapidIteration = true;
    Span<const PlumeCompileConstant> rapidIterationValues;
    // IR 최적화 요청이다(PU4d1). 참이면 Compile이 거짓으로도 컴파일해 실행 값을 맞춰 본다.
    bool optimize = true;
    // 시스템 단계 이미터 목록과 이미터 표지다(PU4e1 — 06.12.11절 요청 더함).
    Span<const PlumeStageEmitter> emitters;
    bool localSpace = false;
    bool determinism = false;
    bool interpolatedSpawn = false;
    // 보간 생성 link 문맥이다(PU5d1 — 08.18.3절 요청 더함).
    PlumeSpawnLink spawnLink = PlumeSpawnLink::None;
    // 갱신만 읽는 속성 미루기와 입자 생성 기본값이다(PU4f1b — 6.12.13절 요청 더함).
    bool deferMissingAttributes = false;
    Span<const PlumeMissingAttribute> missingDefaults;
    Span<const Name> spawnWrittenAttributes;
    // 이 그래프의 스크립트 변수 기본값 모드다(PU4f2c1 — 06.12.16절 요청 더함).
    Span<const PlumeCompileVariable> variables;
    // 다듬기가 버린 입자 속성이다(06.12.11 PU4e2b — 요청 discardedAttributes).
    Span<const PlumeScriptAttribute> discardedAttributes;
    // 처리기 스크립트 옵션이다(PU5g2 — 08.21.3절 요청 더함).
    bool eventSpawn = false;
    bool updateInitialValues = true;
    Name eventName;
};

// 메시지 수다(code가 같은 것).
inline uint32 CountMessages(const PlumeCompiledScript& compiled,
                            PlumeCompileMessageCode code) noexcept {
    uint32 count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code ? 1u : 0u;
    }

    return count;
}

// 메시지마다 code와 subject를 stderr에 찍는다(시험이 기대와 다를 때 원인 진단용).
template <class Messages>
void PrintCompileMessages(const Messages& messages) noexcept {
    for (const PlumeCompileMessage& message : messages) {
        const StringView subject = message.subject.View();
        fprintf(stderr, "  message code %u \"%.*s\"\n", static_cast<uint32>(message.code),
                static_cast<int>(subject.ByteCount()), subject.Data());
    }
}

// 메시지가 code 하나뿐이고 subject가 같은지다(아니면 메시지를 찍는다).
inline bool OnlyMessage(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code,
                        StringView subject) noexcept {
    const bool only = compiled.messages.Size() == 1 && compiled.messages[0].code == code &&
                      compiled.messages[0].subject.View() == subject && !compiled.succeeded;
    if (!only) {
        PrintCompileMessages(compiled.messages);
    }

    return only;
}

// 메시지가 Warning code 하나뿐이고 subject가 같으며 컴파일은 성공했는지다.
inline bool OnlyWarning(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code,
                        StringView subject) noexcept {
    return compiled.messages.Size() == 1 && compiled.messages[0].code == code &&
           compiled.messages[0].severity == PlumeCompileSeverity::Warning &&
           compiled.messages[0].subject.View() == subject && compiled.succeeded;
}

// IR 글을 out에 쓴다.
inline void IrText(const PlumeCompiledScript& compiled, StringBuilderBase& out) noexcept {
    Need(static_cast<bool>(WritePlumeIrText(compiled.ir, out)), "IR text failed");
}

// ScriptRun 기본 ID 표 크기다(영속 ID — free 목록 0..크기−1, 행 수보다 커야 한다).
inline constexpr usize ScriptRunIdCapacity = 64;

// 매개변수 목록(이름·타입 — 목록 차례)으로 만든 데이터셋 1 layout이다(08.15.4절과 같은 규칙).
template <class Parameter>
PlumeDataSetLayout VmRunParameterLayout(Span<const Parameter> parameters) noexcept {
    PlumeDataSetLayout layout;
    for (const Parameter& parameter : parameters) {
        Need(static_cast<bool>(layout.AddVariable(parameter.name.View(), parameter.type)),
             "Plume script test parameter layout failed");
    }

    return layout;
}

// 임시 layout의 주소다(생성자 인자 식 안에서만 산다 — VmRun은 받은 layout을 복사한다).
inline const PlumeDataSetLayout* VmRunAddress(const PlumeDataSetLayout& layout) noexcept {
    return &layout;
}

// 바이트 코드를 layout 열로 rows행 실행하는 바탕이다. 입자 열은 이름으로 채우고 읽고 uniform은
// slot으로 채운다. parameters(시스템 단계 인스턴스 매개변수 layout — 없으면 빔)가 있으면 데이터셋 1
// 입력 열을 만들고 SetParameter로 행마다 채운다(08.15.5절). 영속 ID 표는 free 목록이
// 0..Capacity−1(Capacity는 ScriptRunIdCapacity와 rows 중 큰 것 — 행 r은 Capacity−1−r을 받음)인
// 기본 표를 묶는다. 컴파일 결과(ScriptRun)와 읽은 결과 형식(DataRun — PlumeDataRunTestEnv.h)이
// 쓴다.
struct VmRun {
    VmRun(Span<const uint8> bytecode, const PlumeDataSetLayout& layoutIn, usize rows,
          const PlumeDataSetLayout* parameters = nullptr) noexcept
        : layout(layoutIn), data(rows), uniforms(TestAllocator()), idToIndex(TestAllocator()),
          freeIds(TestAllocator()), spawnedIds(TestAllocator()) {
        const usize capacity = rows > ScriptRunIdCapacity ? rows : ScriptRunIdCapacity;
        Need(static_cast<bool>(idToIndex.TryResize(capacity)) &&
                 static_cast<bool>(freeIds.TryResize(capacity)) &&
                 static_cast<bool>(spawnedIds.TryResize(capacity)),
             "id table failed");
        for (usize index = 0; index < capacity; ++index) {
            idToIndex[index] = -1;
            freeIds[index] = static_cast<int32>(index);
            spawnedIds[index] = -1;
        }

        ids.idToIndex = idToIndex.View();
        ids.freeIds = freeIds.View();
        ids.freeCount = static_cast<int32>(capacity);
        ids.spawnedIds = spawnedIds.View();
        data.ids = &ids;
        PlumeVmLoadRejection rejection;
        Need(static_cast<bool>(PlumeVmProgram::Load(bytecode, program, rejection)),
             "Plume script test program was rejected");
        // 입력 열이 없는 프로그램(보간 생성 link 결과 — 08.18.3절)은 입력 열을 묶지 않는다.
        const PlumeVmDataSetLayout& columns = program.DataSet(0);
        const bool inputs = columns.inputs[static_cast<usize>(PlumeVmComponentKind::Float)] != 0 ||
                            columns.inputs[static_cast<usize>(PlumeVmComponentKind::Int32)] != 0 ||
                            columns.inputs[static_cast<usize>(PlumeVmComponentKind::Half)] != 0;
        for (uint32 index = 0; index < layout.FloatComponentCount(); ++index) {
            if (inputs) {
                data.AddFloatIn();
            }

            data.AddFloatOut();
        }

        for (uint32 index = 0; index < layout.Int32ComponentCount(); ++index) {
            if (inputs) {
                data.AddIntIn();
            }

            data.AddIntOut();
        }

        for (uint32 index = 0; index < layout.HalfComponentCount(); ++index) {
            if (inputs) {
                data.AddHalfIn();
            }

            data.AddHalfOut();
        }

        if (parameters != nullptr) {
            for (int32 index = 0; index < parameters->VariableCount(); ++index) {
                const PlumeDataSetVariable variable = parameters->Variable(index);
                Need(static_cast<bool>(parameterLayout.AddVariable(variable.name, variable.type)),
                     "Plume script test parameter layout failed");
            }
        }

        Need(parameterLayout.HalfComponentCount() == 0,
             "Plume script test parameter has half components");
        for (uint32 index = 0; index < parameterLayout.FloatComponentCount(); ++index) {
            data.AddParameterFloatIn();
        }

        for (uint32 index = 0; index < parameterLayout.Int32ComponentCount(); ++index) {
            data.AddParameterIntIn();
        }

        // 매개변수가 없는데 데이터셋이 더 있으면 이벤트 데이터셋이다(08.21.3절 — 프로그램 선언
        // 열 수대로, 열마다 rows행).
        if (parameterLayout.VariableCount() == 0) {
            for (uint32 set = 1; set < program.DataSetCount(); ++set) {
                const PlumeVmDataSetLayout& declared = program.DataSet(set);
                RunEventSet event;
                const auto add = [&](Array<Column>& columns, uint16 count) noexcept {
                    for (uint16 index = 0; index < count; ++index) {
                        Need(columns.TryPushBack(MakeColumn(rows)).IsOk(), "event column failed");
                    }
                };
                const auto addHalf = [&](Array<HalfColumn>& columns, uint16 count) noexcept {
                    for (uint16 index = 0; index < count; ++index) {
                        Need(columns.TryPushBack(MakeHalfColumn(rows)).IsOk(),
                             "event column failed");
                    }
                };
                add(event.floatIn,
                    declared.inputs[static_cast<usize>(PlumeVmComponentKind::Float)]);
                add(event.intIn, declared.inputs[static_cast<usize>(PlumeVmComponentKind::Int32)]);
                addHalf(event.halfIn,
                        declared.inputs[static_cast<usize>(PlumeVmComponentKind::Half)]);
                add(event.floatOut,
                    declared.outputs[static_cast<usize>(PlumeVmComponentKind::Float)]);
                add(event.intOut,
                    declared.outputs[static_cast<usize>(PlumeVmComponentKind::Int32)]);
                addHalf(event.halfOut,
                        declared.outputs[static_cast<usize>(PlumeVmComponentKind::Half)]);
                Need(data.eventSets.TryPushBack(Move(event)).IsOk(), "event set failed");
            }
        }

        Need(static_cast<bool>(uniforms.TryResize(program.UniformCount())), "uniforms failed");
        for (uint32& slot : uniforms) {
            slot = 0;
        }
    }

    VmRun(const VmRun&) = delete;
    VmRun& operator=(const VmRun&) = delete;

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        auto index = layout.FindVariable(name);
        Need(static_cast<bool>(index), "Plume script test attribute is missing");
        return layout.Variable(index.Value());
    }

    void SetFloat(StringView name, uint32 component, usize row, float value) noexcept {
        data.floatIn[Variable(name).floatStart + component][row] = FloatBits(value);
    }

    // half 열(압축 속성)의 binary16 bit다.
    void SetHalf(StringView name, uint32 component, usize row, uint16 bits) noexcept {
        data.halfIn[Variable(name).halfStart + component][row] = bits;
    }

    uint16 OutHalf(StringView name, uint32 component, usize row) noexcept {
        return data.halfOut[Variable(name).halfStart + component][row];
    }

    void SetInt(StringView name, uint32 component, usize row, int32 value) noexcept {
        data.intIn[Variable(name).int32Start + component][row] = static_cast<uint32>(value);
    }

    // 매개변수 name의 성분 component(float 성분 → int32 성분 차례) 행 row를 bits로 채운다.
    void SetParameter(StringView name, uint32 component, usize row, uint32 bits) noexcept {
        auto index = parameterLayout.FindVariable(name);
        Need(static_cast<bool>(index), "Plume script test parameter is missing");
        const PlumeDataSetVariable variable = parameterLayout.Variable(index.Value());
        Need(component < variable.floatCount + variable.int32Count && row < data.rowCount,
             "Plume script test parameter component is out of range");
        if (component < variable.floatCount) {
            data.parameterFloatIn[variable.floatStart + component][row] = bits;
        } else {
            data.parameterIntIn[variable.int32Start + component - variable.floatCount][row] = bits;
        }
    }

    // uniform slot 하나를 채운다.
    void SetSlot(uint32 slot, uint32 bits) noexcept {
        Need(slot < uniforms.Size(), "Plume script test uniform slot is out of range");
        uniforms[slot] = bits;
    }

    PlumeVmExecutionReport Execute() noexcept {
        data.uniforms = uniforms.View();
        auto report = Run(program, data);
        Need(static_cast<bool>(report), "Plume script test run failed");
        return report.Value();
    }

    float OutFloat(StringView name, uint32 component, usize row) noexcept {
        float value = 0.0f;
        platform::MemoryCopy(&value, &data.floatOut[Variable(name).floatStart + component][row],
                             sizeof(value));
        return value;
    }

    int32 OutInt(StringView name, uint32 component, usize row) noexcept {
        return static_cast<int32>(data.intOut[Variable(name).int32Start + component][row]);
    }

    // 이벤트 데이터셋 set(1부터)의 열이다(08.21.3절 — 출력은 남긴 행 차례, 입력은 noadvance가
    // inputOffset 행을 읽는다).
    RunEventSet& Event(uint32 set) noexcept {
        Need(set >= 1 && set <= data.eventSets.Size(), "Plume script test event set is missing");
        return data.eventSets[set - 1];
    }

    float EventOutFloat(uint32 set, uint32 column, usize row) noexcept {
        float value = 0.0f;
        platform::MemoryCopy(&value, &Event(set).floatOut[column][row], sizeof(value));
        return value;
    }

    int32 EventOutInt(uint32 set, uint32 column, usize row) noexcept {
        return static_cast<int32>(Event(set).intOut[column][row]);
    }

    void SetEventFloat(uint32 set, uint32 column, usize row, float value) noexcept {
        Event(set).floatIn[column][row] = FloatBits(value);
    }

    void SetEventInt(uint32 set, uint32 column, usize row, int32 value) noexcept {
        Event(set).intIn[column][row] = static_cast<uint32>(value);
    }

    const PlumeDataSetLayout& layout;
    PlumeDataSetLayout parameterLayout;
    PlumeVmProgram program;
    RunData data;
    Array<uint32> uniforms;
    Array<int32> idToIndex;
    Array<int32> freeIds;
    Array<int32> spawnedIds;
    PlumeVmIdTable ids;
};

// from 실행의 출력 열을 to 실행의 입력 열로 옮긴다(layout 변수마다, rows행 — 단계 사이 데이터셋).
inline void VmRunCarry(VmRun& from, VmRun& to, const PlumeDataSetLayout& layout,
                       usize rows) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < rows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                to.SetFloat(variable.name, component, row,
                            from.OutFloat(variable.name, component, row));
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                to.SetInt(variable.name, component, row,
                          from.OutInt(variable.name, component, row));
            }
        }
    }
}

// 프로그램 데이터셋이 매개변수 layout과 맞는가(08.15.4절 일치 규칙): 매개변수가 없으면 데이터셋
// 하나, 있으면 둘이고 데이터셋 1은 layout 수만큼의 float·int32 입력뿐이며(half 입력·모든 출력 0)
// ID 명령(acquire_index·acquire_id·update_id)이 없다.
inline bool ParameterProgramFits(const PlumeVmProgram& program,
                                 const PlumeDataSetLayout& parameters) noexcept {
    if (parameters.VariableCount() == 0) {
        return program.DataSetCount() == 1;
    }

    if (program.DataSetCount() != 2) {
        return false;
    }

    constexpr usize floatKind = static_cast<usize>(PlumeVmComponentKind::Float);
    constexpr usize intKind = static_cast<usize>(PlumeVmComponentKind::Int32);
    constexpr usize halfKind = static_cast<usize>(PlumeVmComponentKind::Half);
    const PlumeVmDataSetLayout& columns = program.DataSet(1);
    return columns.inputs[floatKind] == parameters.FloatComponentCount() &&
           columns.inputs[intKind] == parameters.Int32ComponentCount() &&
           columns.inputs[halfKind] == 0 && columns.outputs[floatKind] == 0 &&
           columns.outputs[intKind] == 0 && columns.outputs[halfKind] == 0 &&
           !program.UsesAcquireIndex(1) && !program.UsesAcquireId(1) && !program.UsesUpdateId(1);
}

// 이름 name의 매개변수다(컴파일 결과·읽은 결과 형식 스크립트 — 없으면 nullptr).
template <class Script>
auto FindParameter(const Script& script, StringView name) noexcept
    -> decltype(script.parameters.Data()) {
    for (const auto& parameter : script.parameters) {
        if (parameter.name.View() == name) {
            return &parameter;
        }
    }

    return nullptr;
}

// 성공한 컴파일 결과의 바이트 코드다(실패한 결과는 시험 준비 실패).
inline Span<const uint8> ScriptRunBytecode(const PlumeCompiledScript& compiled) noexcept {
    Need(compiled.succeeded, "Plume script test compile failed");
    return compiled.vm.bytecode.View();
}

// 컴파일 결과를 rows행 실행한다. 입자 열·uniform은 이름으로 채우고 읽는다.
struct ScriptRun : VmRun {
    ScriptRun(const PlumeCompiledScript& compiledIn, usize rows) noexcept
        : VmRun(ScriptRunBytecode(compiledIn), compiledIn.particleLayout, rows,
                VmRunAddress(VmRunParameterLayout(compiledIn.parameters.View()))),
          compiled(compiledIn) {
    }

    void SetUniform(StringView name, uint32 component, uint32 bits) noexcept {
        for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
            if (uniform.name.View() == name) {
                SetSlot(uniform.firstSlot + component, bits);
                return;
            }
        }

        platform::Fatal("Plume script test uniform is missing");
    }

    // 외부 읽기 name(uniform이나 매개변수)이 있는가다.
    bool HasExternal(StringView name) const noexcept {
        for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
            if (uniform.name.View() == name) {
                return true;
            }
        }

        return FindParameter(compiled, name) != nullptr;
    }

    // 외부 읽기 name의 성분 component를 bits로 채운다: uniform이면 slot, 매개변수면 모든 행이다.
    void SetExternal(StringView name, uint32 component, uint32 bits) noexcept {
        if (FindParameter(compiled, name) == nullptr) {
            SetUniform(name, component, bits);
            return;
        }

        for (usize row = 0; row < data.rowCount; ++row) {
            SetParameter(name, component, row, bits);
        }
    }

    const PlumeCompiledScript& compiled;
};

inline constexpr usize OptimizeCheckRows = 8;

// 최적화 전후 비교에서 빼는 스크립트인가: 난수는 명령 자리에 묶이고(PUD77), ID·외부 호출은
// 실행 준비(ID 표·외부 함수)가 따로 있어야 한다.
inline bool OptimizeCheckSkips(const PlumeIrScript& ir) noexcept {
    for (const PlumeIrInstruction& instruction : ir.Instructions()) {
        const bool random =
            instruction.kind == PlumeIrKind::Compute &&
            (instruction.op == PlumeVmOp::Random || instruction.op == PlumeVmOp::RandomI);
        const bool prepared = instruction.kind == PlumeIrKind::AcquireId ||
                              instruction.kind == PlumeIrKind::UpdateId ||
                              instruction.kind == PlumeIrKind::ExternalCall;
        if (random || prepared) {
            return true;
        }
    }

    return false;
}

// 입자 열·uniform을 고정 무늬로 채우고 실행한다.
inline PlumeVmExecutionReport OptimizeCheckExecute(ScriptRun& run) noexcept {
    for (usize column = 0; column < run.data.floatIn.Size(); ++column) {
        for (usize row = 0; row < run.data.rowCount; ++row) {
            run.data.floatIn[column][row] = FloatBits(static_cast<float>(row) * 0.375f -
                                                      static_cast<float>(column) * 1.25f + 0.5f);
        }
    }

    for (usize column = 0; column < run.data.intIn.Size(); ++column) {
        for (usize row = 0; row < run.data.rowCount; ++row) {
            run.data.intIn[column][row] =
                static_cast<uint32>(static_cast<int32>(row) * 3 - static_cast<int32>(column) * 5);
        }
    }

    for (usize slot = 0; slot < run.uniforms.Size(); ++slot) {
        run.uniforms[slot] = FloatBits(static_cast<float>(slot) + 0.5f);
    }

    for (usize column = 0; column < run.data.parameterFloatIn.Size(); ++column) {
        for (usize row = 0; row < run.data.rowCount; ++row) {
            run.data.parameterFloatIn[column][row] =
                FloatBits(static_cast<float>(row) * 0.25f + static_cast<float>(column) + 0.75f);
        }
    }

    for (usize column = 0; column < run.data.parameterIntIn.Size(); ++column) {
        for (usize row = 0; row < run.data.rowCount; ++row) {
            run.data.parameterIntIn[column][row] =
                static_cast<uint32>(static_cast<int32>(row) * 2 + static_cast<int32>(column) * 7);
        }
    }

    // 이벤트 입력 열(처리기 ReadEvent — noadvance라 inputOffset 행만 읽힌다)이다. 행·열마다 다른
    // 값이 되는 무늬다.
    constexpr float EventFloatRowStep = 0.625f;
    constexpr float EventFloatColumnStep = 2.5f;
    constexpr float EventFloatBase = -1.0f;
    constexpr int32 EventIntRowStep = 4;
    for (RunEventSet& set : run.data.eventSets) {
        for (usize column = 0; column < set.floatIn.Size(); ++column) {
            for (usize row = 0; row < run.data.rowCount; ++row) {
                set.floatIn[column][row] =
                    FloatBits(static_cast<float>(row) * EventFloatRowStep +
                              static_cast<float>(column) * EventFloatColumnStep + EventFloatBase);
            }
        }

        for (usize column = 0; column < set.intIn.Size(); ++column) {
            for (usize row = 0; row < run.data.rowCount; ++row) {
                set.intIn[column][row] = static_cast<uint32>(
                    static_cast<int32>(row) * EventIntRowStep + static_cast<int32>(column));
            }
        }
    }

    return run.Execute();
}

// 두 열 목록이 bit까지 같은지다.
inline bool OptimizeCheckSameColumns(const Array<Column>& first,
                                     const Array<Column>& second) noexcept {
    if (first.Size() != second.Size()) {
        return false;
    }

    for (usize column = 0; column < first.Size(); ++column) {
        for (usize row = 0; row < first[column].Size(); ++row) {
            if (first[column][row] != second[column][row]) {
                return false;
            }
        }
    }

    return true;
}

// 두 실행의 출력 열이 bit까지 같은지다(이벤트 데이터셋 출력 포함 — 08.21.3절).
inline bool OptimizeCheckSameOutputs(const ScriptRun& first, const ScriptRun& second) noexcept {
    if (!OptimizeCheckSameColumns(first.data.floatOut, second.data.floatOut) ||
        !OptimizeCheckSameColumns(first.data.intOut, second.data.intOut) ||
        first.data.eventSets.Size() != second.data.eventSets.Size()) {
        return false;
    }

    for (usize set = 0; set < first.data.eventSets.Size(); ++set) {
        if (!OptimizeCheckSameColumns(first.data.eventSets[set].floatOut,
                                      second.data.eventSets[set].floatOut) ||
            !OptimizeCheckSameColumns(first.data.eventSets[set].intOut,
                                      second.data.eventSets[set].intOut)) {
            return false;
        }
    }

    return true;
}

// 두 결과의 포트 원소·외부 함수 선언 테이블이 같은가(9.8.7절 — 최적화·다듬기는 테이블을 바꾸지
// 않는다).
inline bool PortTablesSame(const PlumeCompiledScript& left,
                           const PlumeCompiledScript& right) noexcept {
    if (left.ports.Size() != right.ports.Size() ||
        left.externals.Size() != right.externals.Size()) {
        return false;
    }

    for (usize index = 0; index < left.ports.Size(); ++index) {
        const PlumeCompiledPort& a = left.ports[index];
        const PlumeCompiledPort& b = right.ports[index];
        bool same = a.name == b.name && a.type == b.type && a.kind == b.kind &&
                    a.owner == b.owner && a.script == b.script &&
                    a.scriptVersion == b.scriptVersion && a.emitter == b.emitter &&
                    a.node == b.node && a.mapRead == b.mapRead &&
                    a.sourceEmitter == b.sourceEmitter && a.mapWrites.Size() == b.mapWrites.Size();
        for (usize write = 0; same && write < a.mapWrites.Size(); ++write) {
            same = a.mapWrites[write] == b.mapWrites[write];
        }

        if (!same) {
            return false;
        }
    }

    for (usize index = 0; index < left.externals.Size(); ++index) {
        const PlumeCompiledExternal& a = left.externals[index];
        const PlumeCompiledExternal& b = right.externals[index];
        bool same = a.port == b.port && a.function == b.function &&
                    a.functionVersion == b.functionVersion &&
                    a.specifiers.Size() == b.specifiers.Size();
        for (usize item = 0; same && item < a.specifiers.Size(); ++item) {
            same = a.specifiers[item].key == b.specifiers[item].key &&
                   a.specifiers[item].value == b.specifiers[item].value;
        }

        if (!same) {
            return false;
        }
    }

    return true;
}

// 다듬기를 끈 컴파일과 결과(성공·메시지 수·실행 출력)가 같은지 판정으로 보고한다(시험 대상 —
// 06.12.13절 공용 fixture).
inline void CheckOptimizedSame(PlumeScriptCompileRequest request,
                               const PlumeCompiledScript& optimized) noexcept {
    request.optimize = false;
    auto plain = CompilePlumeScript(request);
    if (!Expect(static_cast<bool>(plain), "CompilePlumeScript without optimize failed", __FILE__,
                __LINE__) ||
        !Expect(plain.Value().succeeded == optimized.succeeded &&
                    plain.Value().messages.Size() == optimized.messages.Size(),
                "Plume optimize changed the compile outcome", __FILE__, __LINE__) ||
        !Expect(PortTablesSame(plain.Value(), optimized), "Plume optimize changed the port tables",
                __FILE__, __LINE__)) {
        return;
    }

    if (!optimized.succeeded || !plain.Value().succeeded || OptimizeCheckSkips(plain.Value().ir)) {
        return;
    }

    ScriptRun first(optimized, OptimizeCheckRows);
    ScriptRun second(plain.Value(), OptimizeCheckRows);
    const PlumeVmExecutionReport firstReport = OptimizeCheckExecute(first);
    const PlumeVmExecutionReport secondReport = OptimizeCheckExecute(second);
    bool sameCounts = true;
    for (usize set = 0; set < PlumeVmMaxDataSets; ++set) {
        sameCounts = sameCounts && firstReport.outputCount[set] == secondReport.outputCount[set];
    }

    Expect(sameCounts && OptimizeCheckSameOutputs(first, second),
           "Plume optimize changed the run results", __FILE__, __LINE__);
}

// 코드 노드다(값 입력 없음, 맵 입력 핀 mapPin — 비면 맵 핀 없음, 출력 Out — outMapPin이 있으면 그
// 맵 출력이 먼저).
inline Guid ScriptCodeNode(ScriptEnv& env, ScriptDoc& doc, StringView code, StringView type,
                           StringView mapPin, bool expression = false,
                           StringView outMapPin = {}) noexcept {
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    properties.expression = expression;
    if (mapPin.IsEmpty()) {
        env.Pins(properties.inputs, {});
    } else {
        env.Pins(properties.inputs, {{mapPin, "parameterMap"}});
    }

    if (outMapPin.IsEmpty()) {
        env.Pins(properties.outputs, {{"Out", type}});
    } else {
        env.Pins(properties.outputs, {{outMapPin, "parameterMap"}, {"Out", type}});
    }
    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

} // namespace rocks::plume_compiler_test
