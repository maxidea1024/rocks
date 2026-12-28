#include "SoundGraphToolsTestEnv.h"

#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraphTools/GraphActions.h>
#include <Object/NativeClass.h>
#include <Platform/PlatformMath.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// 화면에서 노드를 만들고 핀 값을 고치는 schema 시험이다(Docs/Design/AudioSystem 3.60a.6절): 메뉴로
// 만드는 모든 종류, 멤버 이름, 노드 제목, 핀 값의 기본값·저장·거부, Patch 기본값 사본.
namespace sound_graph_schema_edit_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueInfo;
using nodegraph::GraphPinValueKind;
using nodegraph::GraphPinValueReject;

constexpr uint64 SchemaEditSource = 1;
constexpr uint64 SchemaEditIdSeed = 0x534e445343484544ull;
constexpr Guid SchemaEditPatchId{0x534e445343484544ull, 90};
constexpr Guid SchemaEditClipId{0x534e445343484544ull, 91};
constexpr float EditedGain = 0.375f;
constexpr float PatchGain = 2.5f;
constexpr float ChangedPatchGain = 3.5f;

// 정규 문서 위 mutator다(배치는 노드마다 원점).
struct SchemaScene {
    explicit SchemaScene(SoundDocument& source) noexcept
        : document(source), layout(source.env.allocator), ids(SchemaEditIdSeed, SchemaEditPatchId),
          mutator(source.document, layout, source.env.registry, ids) {
        SoundToolsEnv& env = source.env;
        ready = source.ready && nodegraph::CanonicalizeGraphDocument(source.document, nullptr,
                                                                     env.names, env.allocator)
                                    .IsOk();
        for (const nodegraph::Graph& graph : source.document.graphs) {
            nodegraph::GraphLayout placed(env.allocator);
            placed.graph = graph.id;
            for (const nodegraph::GraphNode& node : graph.nodes) {
                nodegraph::NodeLayout at(env.allocator);
                at.node = node.id;
                ready = ready && placed.nodes.TryPushBack(Move(at)).IsOk();
            }

            ready = ready && layout.graphs.TryPushBack(Move(placed)).IsOk();
        }

        ready = ready && mutator.Initialize().IsOk();
    }

    bool Execute(const nodegraph::GraphCommandList& list) noexcept {
        return mutator.Execute(SchemaEditSource, mutator.Revision(), list).IsOk();
    }

    // node의 pin에 value를 넣는다. 만든 명령 수이고, 거부나 실패면 오류다.
    Result<usize> Edit(Guid node, StringView pin, const GraphPinValue& value) noexcept;

    SoundDocument& document;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    nodegraph::GraphMutator mutator;
    GraphPinValueReject reject;
    bool ready = false;
};

// 노드 입력 핀 하나의 질의다. 핀 목록은 등록표가 만든 것을 쥔다.
struct PinProbe {
    PinProbe(SoundDocument& document, Guid node, StringView pin) noexcept
        : env(document.env), pins(document.env.allocator) {
        query.graph = SoundMainGraphId;
        query.node = document.Find(node);
        query.pin = env.Intern(pin);
        query.allocator = &env.allocator;
        found =
            query.node != nullptr &&
            env.registry
                .CollectPins(document.document, document.Graph(SoundMainGraphId), *query.node, pins)
                .IsOk();
        query.descriptor = found ? pins.Find(query.pin) : nullptr;
        found = query.descriptor != nullptr;
        query.type = found ? query.descriptor->type : nodegraph::UnresolvedPinType;
    }

    GraphPinValueInfo Describe() noexcept {
        GraphPinValueInfo info;
        found = found && env.catalog.Schema().DescribePinValue(query, info).IsOk();
        return info;
    }

    SoundToolsEnv& env;
    nodegraph::PinList pins;
    nodegraph::GraphPinValueQuery query;
    bool found = false;
};

Result<usize> SchemaScene::Edit(Guid node, StringView pin, const GraphPinValue& value) noexcept {
    PinProbe probe(document, node, pin);
    const GraphPinValueInfo info = probe.Describe();
    if (!probe.found) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    nodegraph::GraphReadView view = mutator.View();
    probe.query.view = &view;
    nodegraph::GraphCommandList list(document.env.allocator);
    reject = GraphPinValueReject{};
    if (auto built = nodegraph::BuildPinValueCommands(document.env.catalog.Schema(), probe.query,
                                                      info, value, list, reject);
        !built) {
        return Result<usize>::Failure(built.Error());
    }

    if (list.Size() != 0 && !Execute(list)) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<usize>::Success(list.Size());
}

GraphPinValue FloatValueOf(double value) noexcept {
    GraphPinValue result;
    result.kind = GraphPinValueKind::Float;
    result.components[0] = value;
    return result;
}

GraphPinValue IntegerValueOf(int64 value) noexcept {
    GraphPinValue result;
    result.kind = GraphPinValueKind::Integer;
    result.integer = value;
    return result;
}

GraphPinValue BoolValueOf(bool value) noexcept {
    GraphPinValue result;
    result.kind = GraphPinValueKind::Bool;
    result.boolean = value;
    return result;
}

GraphPinValue TextValueOf(StringView value) noexcept {
    GraphPinValue result;
    result.kind = GraphPinValueKind::Text;
    result.text = value;
    return result;
}

GraphPinValue AssetValueOf(Guid value) noexcept {
    GraphPinValue result;
    result.kind = GraphPinValueKind::Asset;
    result.asset = value;
    return result;
}

bool SameValue(const GraphPinValue& left, const GraphPinValue& right) noexcept {
    return left.kind == right.kind && left.boolean == right.boolean &&
           left.integer == right.integer && left.components[0] == right.components[0] &&
           left.text == right.text && left.asset == right.asset;
}

// type 종류의 새 노드 속성이다. named면 이름을 정한다(메뉴에서 만들 때).
Result<void> WriteNew(SoundDocument& document, StringView type, bool named,
                      Array<uint8>& out) noexcept {
    SoundToolsEnv& env = document.env;
    const nodegraph::RegisteredNodeType* registered =
        env.registry.FindNodeType(env.Intern(SoundGraphDomainName), env.Intern(type));
    if (registered == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::SeededGraphIdSource ids(SchemaEditIdSeed, SchemaEditPatchId);
    const nodegraph::GraphReadView view(document.document, env.registry);
    return env.catalog.Schema().WriteNewNodeProperties(view, registered->descriptor,
                                                       named ? &ids : nullptr, env.allocator, out);
}

// type 노드를 메뉴와 같은 속성으로 더한다.
Guid AddNew(SoundDocument& document, StringView type) noexcept {
    Array<uint8> bytes(document.env.allocator);
    if (!WriteNew(document, type, true, bytes)) {
        platform::Fatal("Sound graph schema test node was not written");
    }

    return document.Add(type, bytes);
}

bool TitleIs(SoundDocument& document, const nodegraph::GraphNode& node,
             StringView expected) noexcept {
    nodegraph::GraphNodeTitle title(document.env.allocator);
    const nodegraph::GraphReadView view(document.document, document.env.registry);
    return document.env.catalog.Schema()
               .DescribeNodeTitle(view, node, document.env.allocator, title)
               .IsOk() &&
           title.name.View() == expected && title.details.IsEmpty();
}

bool TitleIs(SoundDocument& document, Guid node, StringView expected) noexcept {
    const nodegraph::GraphNode* found = document.Find(node);
    return found != nullptr && TitleIs(document, *found, expected);
}

Array<uint8> VariableRecord(SoundToolsEnv& env, StringView name, float value) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph schema test variable was not named");
    }

    properties.floatValue = value;
    return env.Save(properties);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

// Float 입력 "Amount" 하나를 값 출력에 잇는 Patch의 공급자다.
void AddAmountPatch(SoundToolsEnv& env, SoundGraphPatchSources& sources, float amount) noexcept {
    SoundDocument patch(env);
    const Guid input = patch.AddInput("Sound.Input.Float", "Amount", amount);
    SoundGraphOutputProperties output(env.objects.ObjectAllocator());
    const bool named = output.name.TryAssign("Result").IsOk();
    const Guid result = patch.Add("Sound.ValueOutput.Float", env.Save(output));
    patch.Connect(input, "Value", result, "Value");
    if (!named || !patch.ready ||
        !nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, env.names, env.allocator) ||
        !sources.Add(SchemaEditPatchId, "Patch", patch.document)) {
        platform::Fatal("Sound graph schema test patch was not added");
    }
}

} // namespace

// 메뉴의 모든 항목이 노드를 만든다. 등록한 종류가 하나도 빠지지 않고, 한 문서에 모두 만들어도
// 입력·값 출력 이름이 겹치지 않으며, 같은 타입의 변수 노드 셋은 한 변수를 가리킨다.
TEST(SoundGraphSchemaEdit_MenuMakesEveryNodeType) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    SchemaScene scene(document);
    REQUIRE(scene.ready);
    nodegraph::GraphReadView view = scene.mutator.View();
    nodegraph::GraphMenuQuery query;
    query.view = &view;
    query.layout = &scene.layout;
    query.graph = SoundMainGraphId;
    Array<nodegraph::GraphActionEntry> actions(env.allocator);
    REQUIRE(nodegraph::CollectGraphActions(query, env.allocator, actions));
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        bool listed = type.displayName.IsEmpty();
        for (const nodegraph::GraphActionEntry& action : actions) {
            listed = listed || action.nodeType == env.Intern(type.type);
        }

        CHECK(listed);
    }

    for (const nodegraph::GraphActionEntry& action : actions) {
        nodegraph::GraphCommandList list(env.allocator);
        nodegraph::GraphReadView current = scene.mutator.View();
        query.view = &current;
        CHECK(nodegraph::BuildGraphActionCommands(query, action, scene.ids, env.allocator, list));
        CHECK(scene.Execute(list));
    }

    const nodegraph::Graph& graph = document.Graph(SoundMainGraphId);
    CHECK(graph.nodes.Size() == actions.Size());
    Array<String> members(env.allocator);
    Array<String> variables(env.allocator);
    Array<SoundPinType> variableTypes(env.allocator);
    for (const nodegraph::GraphNode& node : graph.nodes) {
        const SoundDocumentNodeType* type = env.catalog.Find(node.type);
        if (type == nullptr) {
            continue;
        }

        nodegraph::GraphNodeTitle described(env.allocator);
        REQUIRE(env.catalog.Schema().DescribeNodeTitle(view, node, env.allocator, described));
        String& title = described.name;
        if (type->role == SoundDocumentRole::Input ||
            type->role == SoundDocumentRole::ValueOutput) {
            CHECK(!title.IsEmpty());
            for (const String& other : members) {
                CHECK(other.View() != title.View());
            }

            REQUIRE(members.TryPushBack(Move(title)));
        } else if (type->role == SoundDocumentRole::VariableGet) {
            for (usize at = 0; at < variables.Size(); ++at) {
                CHECK(variables[at].View() != title.View());
                CHECK(variableTypes[at] != type->valueType);
            }

            REQUIRE(variables.TryPushBack(Move(title)));
            REQUIRE(variableTypes.TryPushBack(type->valueType));
        }
    }

    CHECK(!members.IsEmpty() && !variables.IsEmpty());
    for (const nodegraph::GraphNode& node : graph.nodes) {
        const SoundDocumentNodeType* type = env.catalog.Find(node.type);
        if (type == nullptr || (type->role != SoundDocumentRole::VariableSet &&
                                type->role != SoundDocumentRole::VariableGetDelayed)) {
            continue;
        }

        // "Get X"의 X가 "Set X"·"Get Delayed X"의 X와 같다.
        constexpr StringView GetPrefix = "Get ";
        const StringView prefix =
            type->role == SoundDocumentRole::VariableSet ? "Set " : "Get Delayed ";
        bool joined = false;
        for (usize at = 0; at < variables.Size(); ++at) {
            if (variableTypes[at] != type->valueType) {
                continue;
            }

            StringBuilder<> expected(env.allocator);
            const StringView name = variables[at].View().SliceBytes(
                GetPrefix.ByteCount(), variables[at].ByteCount() - GetPrefix.ByteCount());
            REQUIRE(expected.TryAppend(prefix) && expected.TryAppend(name));
            joined = TitleIs(document, node, expected.View());
        }

        CHECK(joined);
    }
}

// 이름: 입력과 값 출력은 서로도, 대소문자만 달라도 겹치지 않는다. 시험 노드는 이름이 없다. 읽을 수
// 없는 노드가 있으면 실패한다. 이름이 없는 종류는 그래도 만들 수 있다.
TEST(SoundGraphSchemaEdit_MemberNames) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    CHECK(TitleIs(document, AddNew(document, "Sound.Input.Float"), "Input"));
    CHECK(TitleIs(document, AddNew(document, "Sound.Input.Int"), "Input_1"));
    CHECK(TitleIs(document, AddNew(document, "Sound.ValueOutput.Float"), "Output"));
    (void)document.AddInput("Sound.Input.Bool", "output_1", 0.0f);
    CHECK(TitleIs(document, AddNew(document, "Sound.ValueOutput.Bool"), "Output_2"));

    Array<uint8> probe(env.allocator);
    REQUIRE(WriteNew(document, "Sound.Input.Float", false, probe));
    auto reader = nodegraph::NodePropertyReader::Open(
        env.allocator, probe.View(), GeneratedType<SoundGraphInputProperties>::Schema());
    REQUIRE(reader);
    auto name = reader.Value().ReadText("name");
    REQUIRE(name);
    CHECK(name.Value().IsEmpty());

    Array<uint8> broken(env.allocator);
    REQUIRE(broken.TryPushBack(uint8{0xff}));
    const Guid unreadable = document.Add("Sound.Input.Float", broken);
    REQUIRE(document.ready);
    Array<uint8> out(env.allocator);
    CHECK(!WriteNew(document, "Sound.Input.Float", true, out));
    CHECK(!WriteNew(document, "Sound.ValueOutput.Float", true, out));
    CHECK(WriteNew(document, "Sound.VariableGet.Float", true, out));
    CHECK(WriteNew(document, "Sound.Delay", true, out));
    // 제목은 종류 이름으로 남는다.
    CHECK(TitleIs(document, unreadable, ""));
}

// 변수: Get은 이름순 첫 변수의 속성을 처음 값까지 복사한다. Set은 Set이 없는 변수를 고르고, 모두
// 있으면 새 변수다. 다른 타입의 변수는 잇지 않지만 이름은 겹치지 않는다.
TEST(SoundGraphSchemaEdit_VariablesJoin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Array<uint8> second = VariableRecord(env, "Beta", 2.0f);
    const Array<uint8> first = VariableRecord(env, "Alpha", 1.0f);
    (void)document.Add("Sound.VariableGet.Float", second);
    (void)document.Add("Sound.VariableGet.Float", first);
    REQUIRE(document.ready);

    const Guid get = AddNew(document, "Sound.VariableGetDelayed.Float");
    CHECK(SameBytes(document.Find(get)->properties.bytes.View(), first.View()));
    CHECK(TitleIs(document, get, "Get Delayed Alpha"));
    const Guid set = AddNew(document, "Sound.VariableSet.Float");
    CHECK(TitleIs(document, set, "Set Alpha"));
    const Guid other = AddNew(document, "Sound.VariableSet.Float");
    CHECK(TitleIs(document, other, "Set Beta"));
    CHECK(SameBytes(document.Find(other)->properties.bytes.View(), second.View()));
    const Guid fresh = AddNew(document, "Sound.VariableSet.Float");
    CHECK(TitleIs(document, fresh, "Set Variable"));
    const Guid integer = AddNew(document, "Sound.VariableGet.Int");
    CHECK(TitleIs(document, integer, "Get Variable_1"));
}

// 런타임 노드 전체: 값 칸이 있는 입력의 기본값은 컴파일러가 이어지지 않은 핀에 쓰는 설명
// 기본값이다. 값 칸은 값 숨김 핀에 없다.
TEST(SoundGraphSchemaEdit_DefaultsMatchRuntime) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    auto layout = UniquePtr<SoundNodeLayout>::TryMake(env.allocator);
    REQUIRE(layout);
    uint32 checked = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.role != SoundDocumentRole::Runtime) {
            continue;
        }

        *layout.Value() = SoundNodeLayout{};
        const SoundNodeType* runtime = FindSoundNodeType(type.runtimeId);
        REQUIRE(runtime != nullptr && runtime->describe(type.settings, *layout.Value()));
        SoundDocument document(env);
        const Guid node = document.Add(type.type);
        REQUIRE(document.ready);
        for (uint32 at = 0; at < layout.Value()->inputCount; ++at) {
            const SoundPinDesc& pin = layout.Value()->inputs[at];
            PinProbe probe(document, node, pin.name);
            const GraphPinValueInfo info = probe.Describe();
            CHECK(probe.found);
            if (!probe.found || info.kind == GraphPinValueKind::None) {
                continue;
            }

            ++checked;
            CHECK(probe.query.descriptor->valuePolicy == nodegraph::PinValuePolicy::Editable);
            switch (pin.type) {
            case SoundPinType::Float:
                CHECK(SameValue(info.defaultValue,
                                FloatValueOf(static_cast<double>(pin.defaultValue.floatValue))));
                break;
            case SoundPinType::Time:
                CHECK(SameValue(info.defaultValue, FloatValueOf(pin.defaultValue.timeValue)));
                break;
            case SoundPinType::Int:
                CHECK(SameValue(info.defaultValue, IntegerValueOf(pin.defaultValue.intValue)));
                break;
            case SoundPinType::Bool:
                CHECK(SameValue(info.defaultValue, BoolValueOf(pin.defaultValue.boolValue)));
                break;
            case SoundPinType::String:
                CHECK(SameValue(info.defaultValue, TextValueOf("")));
                break;
            case SoundPinType::Clip:
                CHECK(SameValue(info.defaultValue, AssetValueOf(Guid{})));
                CHECK(info.assetType == ObjectTypeIdOf<SoundClip>());
                break;
            case SoundPinType::WaveTableBank:
                CHECK(SameValue(info.defaultValue, AssetValueOf(Guid{})));
                CHECK(info.assetType == ObjectTypeIdOf<WaveTableBank>());
                break;
            default:
                CHECK(false);
                break;
            }
        }
    }

    CHECK(checked > 0);
}

// 값마다 쓰고 읽으면 같다. 범위 밖 Float·Int는 사유와 함께 거부하고 저장 값은 그대로다.
TEST(SoundGraphSchemaEdit_PinValuesRoundTrip) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid real = AddNew(document, "Sound.ValueOutput.Float");
    const Guid integer = AddNew(document, "Sound.ValueOutput.Int");
    const Guid boolean = AddNew(document, "Sound.ValueOutput.Bool");
    const Guid time = AddNew(document, "Sound.ValueOutput.Time");
    const Guid text = AddNew(document, "Sound.ValueOutput.String");
    const Guid clip = AddNew(document, "Sound.ValueOutput.Clip");
    SchemaScene scene(document);
    REQUIRE(scene.ready);
    const auto stored = [&](Guid node, const GraphPinValue& expected) noexcept {
        PinProbe probe(document, node, SoundValueOutputPinName);
        const nodegraph::PinValueEntry* entry =
            probe.found ? nodegraph::FindInputDefault(*probe.query.node, probe.query.pin) : nullptr;
        GraphPinValue read;
        return entry != nullptr &&
               env.catalog.Schema()
                   .DecodePinValue(probe.query, entry->value.bytes.View(), read)
                   .IsOk() &&
               SameValue(read, expected);
    };
    const auto edits = [&](Guid node, const GraphPinValue& value) noexcept {
        auto edited = scene.Edit(node, SoundValueOutputPinName, value);
        return edited && edited.Value() == 1 && stored(node, value);
    };

    CHECK(edits(real, FloatValueOf(0.25)));
    CHECK(edits(integer, IntegerValueOf(NumericLimits<int32>::Min())));
    CHECK(edits(integer, IntegerValueOf(NumericLimits<int32>::Max())));
    CHECK(edits(boolean, BoolValueOf(true)));
    CHECK(edits(time, FloatValueOf(1.0 / 3.0)));
    CHECK(edits(text, TextValueOf("한글 text")));
    CHECK(edits(clip, AssetValueOf(SchemaEditClipId)));
    // 비우면 저장 값이 사라진다.
    auto cleared = scene.Edit(clip, SoundValueOutputPinName, AssetValueOf(Guid{}));
    CHECK(cleared && document.Find(clip)->inputDefaults.IsEmpty());

    const nodegraph::GraphSchema& schema = env.catalog.Schema();
    auto tooLarge = scene.Edit(real, SoundValueOutputPinName, FloatValueOf(1.0e300));
    CHECK(!tooLarge && tooLarge.Error() == ErrorCode::InvalidArgument);
    CHECK(!schema.PinValueRejectMessage(scene.reject.reasonCode).IsEmpty());
    CHECK(stored(real, FloatValueOf(0.25)));
    // 유한하지 않은 값은 재생 상수로 쓸 수 없다.
    const double notFinite[] = {platform::PlatformMath::Infinity<double>(),
                                -platform::PlatformMath::Infinity<double>(),
                                platform::PlatformMath::QuietNaN<double>()};
    for (const double value : notFinite) {
        const Guid targets[] = {real, time};
        for (const Guid node : targets) {
            auto refused = scene.Edit(node, SoundValueOutputPinName, FloatValueOf(value));
            CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
            // 공용 검사가 schema보다 먼저 막는다.
            CHECK(scene.reject.nonFinite && scene.reject.reasonCode == 0);
        }
    }

    CHECK(stored(real, FloatValueOf(0.25)) && stored(time, FloatValueOf(1.0 / 3.0)));
    const int64 beyond = static_cast<int64>(NumericLimits<int32>::Max()) + 1;
    auto tooBig = scene.Edit(integer, SoundValueOutputPinName, IntegerValueOf(beyond));
    CHECK(!tooBig && tooBig.Error() == ErrorCode::InvalidArgument);
    CHECK(!schema.PinValueRejectMessage(scene.reject.reasonCode).IsEmpty());
    CHECK(stored(integer, IntegerValueOf(NumericLimits<int32>::Max())));

    // 손상된 저장 값은 CorruptData다.
    PinProbe probe(document, real, SoundValueOutputPinName);
    REQUIRE(probe.found);
    const uint8 broken[] = {0xff};
    GraphPinValue read;
    CHECK(schema.DecodePinValue(probe.query, Span<const uint8>(broken), read).Error() ==
          ErrorCode::CorruptData);
}

// 고친 값은 컴파일한 프로그램에 든다. 기본값을 넣으면 저장 값이 사라진다. Audio 핀에는 칸이 없다.
TEST(SoundGraphSchemaEdit_EditedValueCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid level = document.AddInput("Sound.Input.Float", "Level", 1.0f);
    const Guid gain = document.Add("Sound.Gain");
    const Guid convert = document.Add("Sound.Convert.FloatToAudio");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(level, "Value", convert, "In");
    document.Connect(convert, "Out", gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
    SchemaScene scene(document);
    REQUIRE(scene.ready);
    PinProbe audio(document, gain, "In");
    CHECK(audio.Describe().kind == GraphPinValueKind::None);
    CHECK(audio.found);

    auto edited = scene.Edit(gain, "Gain", FloatValueOf(static_cast<double>(EditedGain)));
    REQUIRE(edited);
    CHECK(edited.Value() == 1);
    const auto compiledWith = [&](float value) noexcept {
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, {});
        bool found = false;
        if (compiled) {
            for (const SoundGraphConstant& constant : compiled.Value()->Constants()) {
                found = found || (constant.value.type == SoundPinType::Float &&
                                  constant.value.floatValue == value);
            }
        }

        return found;
    };

    CHECK(compiledWith(EditedGain));
    PinProbe probe(document, gain, "Gain");
    const GraphPinValue initial = probe.Describe().defaultValue;
    auto reset = scene.Edit(gain, "Gain", initial);
    REQUIRE(reset);
    CHECK(reset.Value() == 1);
    CHECK(document.Find(gain)->inputDefaults.IsEmpty());
    CHECK(!compiledWith(EditedGain));
}

// Patch 핀: 갱신이 Patch의 기본값을 사본에 옮긴다. Patch의 기본값만 바뀌어도 다시 옮기고, 같으면
// 그대로다. 0은 Patch의 기본값과 다르므로 저장 값으로 남는다.
TEST(SoundGraphSchemaEdit_PatchDefaults) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = AssetId{SchemaEditPatchId};
    const Guid call = document.Add("Sound.Patch", env.Save(properties));
    SchemaScene scene(document);
    REQUIRE(scene.ready);
    const auto refresh = [&](float amount) noexcept {
        SoundGraphPatchSources patches(env.allocator);
        AddAmountPatch(env, patches, amount);
        nodegraph::GraphCommandList list(env.allocator);
        SoundPatchRefreshResult result;
        const bool ok = RefreshSoundGraphPatchNodes(
                            scene.mutator.View(), patches, env.catalog, env.names, env.objects,
                            env.objects.OwnerAccess(), env.allocator, list, result)
                            .IsOk() &&
                        (list.Size() == 0 || scene.Execute(list));
        return ok ? result.updated : NumericLimits<uint32>::Max();
    };

    CHECK(refresh(PatchGain) == 1);
    CHECK(refresh(PatchGain) == 0);
    {
        PinProbe probe(document, call, "Amount");
        CHECK(
            SameValue(probe.Describe().defaultValue, FloatValueOf(static_cast<double>(PatchGain))));
        CHECK(probe.found);
    }

    auto zero = scene.Edit(call, "Amount", FloatValueOf(0.0));
    REQUIRE(zero);
    CHECK(zero.Value() == 1);
    CHECK(document.Find(call)->inputDefaults.Size() == 1);
    CHECK(refresh(ChangedPatchGain) == 1);
    CHECK(refresh(ChangedPatchGain) == 0);
    // 맞춤은 사용자가 넣은 값을 지우지 않는다.
    CHECK(document.Find(call)->inputDefaults.Size() == 1);
    {
        PinProbe probe(document, call, "Amount");
        CHECK(SameValue(probe.Describe().defaultValue,
                        FloatValueOf(static_cast<double>(ChangedPatchGain))));
    }

    auto same = scene.Edit(call, "Amount", FloatValueOf(static_cast<double>(ChangedPatchGain)));
    REQUIRE(same);
    CHECK(document.Find(call)->inputDefaults.IsEmpty());
}

// Patch의 clip 입력: 사본의 clip이 기본값이다. 비우면 "clip 없음"이 저장 값으로 남고, 같은 clip을
// 고르면 저장 값이 사라진다.
TEST(SoundGraphSchemaEdit_PatchClipDefault) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    SoundPinValue value(env.objects.ObjectAllocator());
    value.clipAsset = AssetId{SchemaEditClipId};
    SoundPatchPin pin(env.objects.ObjectAllocator());
    pin.type = static_cast<int32>(SoundPinType::Clip);
    REQUIRE(pin.name.TryAssign("Clip") && pin.defaultValue.TryAppend(env.Save(value).View()));
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = AssetId{SchemaEditPatchId};
    REQUIRE(properties.inputs.TryPushBack(Move(pin)));
    const Guid call = document.Add("Sound.Patch", env.Save(properties));
    SchemaScene scene(document);
    REQUIRE(scene.ready);
    {
        PinProbe probe(document, call, "Clip");
        CHECK(SameValue(probe.Describe().defaultValue, AssetValueOf(SchemaEditClipId)));
        CHECK(probe.found);
    }

    REQUIRE(scene.Edit(call, "Clip", AssetValueOf(Guid{})));
    CHECK(document.Find(call)->inputDefaults.Size() == 1);
    REQUIRE(scene.Edit(call, "Clip", AssetValueOf(SchemaEditClipId)));
    CHECK(document.Find(call)->inputDefaults.IsEmpty());
}

} // namespace sound_graph_schema_edit_tests_file
