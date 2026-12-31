#include "../Private/SoundValueRecord.h"
#include "SoundGraphMemberTestScene.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphReadView.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphPromote.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// 핀 올리기 시험이다(Docs/Design/AudioSystem 3.60a.8절): 모든 노드 종류의 모든 핀, 타입마다 값
// 옮기기, Patch 기본값 사본, 이름, 이어진 핀, 고른 노드 전체 올리기, 되돌리기.
namespace sound_graph_promote_tests_file {

using namespace sound_graph_member_test_scene;
using nodegraph::PinDirection;

namespace {

constexpr Guid PromoteClip{0x534e445052434c50ull, 1};
constexpr Guid PromoteBank{0x534e44505242414eull, 2};
constexpr Guid PromotePatchId{0x534e445052504154ull, 3};
constexpr float PromoteFloat = 0.25f;
constexpr int32 PromoteInt = 7;
constexpr double PromoteTime = 1.5;

constexpr SoundGraphPromotion Promotions[] = {
    SoundGraphPromotion::Input, SoundGraphPromotion::Output, SoundGraphPromotion::Variable,
    SoundGraphPromotion::DeferredVariable};

// 모든 값 칸을 채운 값이다. 타입마다 자기 칸만 옮겨야 한다.
template <class Struct>
void FillValue(Struct& value, Allocator& allocator) noexcept {
    value.floatValue = PromoteFloat;
    value.intValue = PromoteInt;
    value.boolValue = true;
    value.timeValue = PromoteTime;
    value.clipAsset = AssetId{PromoteClip};
    value.waveTableBankAsset = AssetId{PromoteBank};
    SoundArrayElementValue element(allocator);
    element.floatValue = PromoteFloat;
    element.clipAsset = AssetId{PromoteClip};
    if (!value.stringValue.TryAssign("text") || !value.arrayValue.TryPushBack(Move(element))) {
        platform::Fatal("Sound graph promote test value was not filled");
    }
}

// value에 type의 칸만 있는지다.
template <class Struct>
bool HoldsOnly(const Struct& value, SoundPinType type) noexcept {
    const bool real = type == SoundPinType::Float;
    const bool integer = type == SoundPinType::Int;
    const bool boolean = type == SoundPinType::Bool;
    const bool time = type == SoundPinType::Time;
    const bool clip = type == SoundPinType::Clip;
    const bool bank = type == SoundPinType::WaveTableBank;
    const bool text = type == SoundPinType::String;
    const bool array = !real && !integer && !boolean && !time && !clip && !bank && !text &&
                       type != SoundPinType::Audio && type != SoundPinType::Trigger;
    return (value.floatValue == PromoteFloat) == real &&
           (value.intValue == PromoteInt) == integer && value.boolValue == boolean &&
           (value.timeValue == PromoteTime) == time &&
           (value.clipAsset.value == PromoteClip) == clip &&
           (value.waveTableBankAsset.value == PromoteBank) == bank &&
           value.stringValue.IsEmpty() == !text && value.arrayValue.Size() == (array ? 1u : 0u);
}

struct PromoteScene : MemberScene {
    using MemberScene::MemberScene;

    bool Can(const SoundGraphPinRef& pin, SoundGraphPromotion promotion,
             bool patch = false) noexcept {
        bool can = false;
        CHECK(Run(
            [&](const SoundGraphMemberEditContext& context, nodegraph::GraphCommandList&) noexcept {
                auto judged = CanPromoteSoundGraphPin(context, pin, promotion);
                can = judged && judged.Value();
                return judged.IsOk();
            },
            patch));
        return can;
    }

    // 올린다. 돌려주는 값은 새 노드다(실패하면 null).
    const nodegraph::GraphNode* Promote(const SoundGraphPinRef& pin, SoundGraphPromotion promotion,
                                        bool patch = false) noexcept {
        Guid created{};
        const bool done = Run(
            [&](const SoundGraphMemberEditContext& context,
                nodegraph::GraphCommandList& list) noexcept {
                auto made = PromoteSoundGraphPin(context, pin, promotion, layout, ids, list);
                created = made ? made.Value() : Guid{};
                return made.IsOk();
            },
            patch);
        return done ? document.Find(created) : nullptr;
    }

    bool PromoteAll(Span<const Guid> nodes, bool shared, Array<Guid>& created,
                    bool patch = false) noexcept {
        created.Clear();
        return Run(
            [&](const SoundGraphMemberEditContext& context,
                nodegraph::GraphCommandList& list) noexcept {
                return PromoteSoundGraphInputs(context, SoundMainGraphId, nodes, shared, layout,
                                               ids, list, created)
                    .IsOk();
            },
            patch);
    }

    uint32 Promotable(Span<const Guid> nodes) noexcept {
        uint32 count = 0;
        CHECK(Run(
            [&](const SoundGraphMemberEditContext& context, nodegraph::GraphCommandList&) noexcept {
                auto counted = CountPromotableSoundGraphNodes(context, SoundMainGraphId, nodes);
                count = counted ? counted.Value() : 0;
                return counted.IsOk();
            }));
        return count;
    }

    // pin에 이어진 다른 끝의 노드다(없으면 0).
    Guid Joined(const SoundGraphPinRef& pin) noexcept {
        for (const nodegraph::GraphEdge& edge : document.Graph(pin.graph).edges) {
            if (pin.direction == PinDirection::Input && edge.toNode == pin.node &&
                edge.toPin == pin.pin) {
                return edge.fromNode;
            }

            if (pin.direction == PinDirection::Output && edge.fromNode == pin.node &&
                edge.fromPin == pin.pin) {
                return edge.toNode;
            }
        }

        return Guid{};
    }

    Vec2 PositionOf(Guid node) noexcept {
        for (const nodegraph::NodeLayout& at : layout.graphs[0].nodes) {
            if (at.node == node) {
                return at.position;
            }
        }

        return Vec2{};
    }

    StringView NameOf(const nodegraph::GraphNode& node) noexcept {
        for (const SoundGraphMember& member : members.members) {
            for (const SoundGraphMemberNode& each : members.NodesOf(member)) {
                if (each.node == node.id) {
                    return member.name.View();
                }
            }
        }

        return {};
    }

    template <class Properties>
    bool Load(const nodegraph::GraphNode& node, Properties& out) noexcept {
        SoundToolsEnv& env = document.env;
        return LoadSoundRecord(env.objects, env.objects.OwnerAccess(), env.allocator,
                               node.properties.bytes.View(), out)
            .IsOk();
    }
};

SoundGraphPinRef PinOf(SoundToolsEnv& env, Guid node, StringView pin,
                       PinDirection direction = PinDirection::Input) noexcept {
    return {SoundMainGraphId, node, env.Intern(pin), direction};
}

// 오류 진단의 코드 목록이다(같은 코드도 개수만큼).
Array<uint32> ErrorCodes(SoundDocument& document, bool patch) noexcept {
    SoundToolsEnv& env = document.env;
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    const SoundGraphCompileInput input{document.document,
                                       env.registry,
                                       env.catalog,
                                       env.names,
                                       {},
                                       SoundTestAssetId,
                                       false,
                                       {},
                                       {},
                                       {},
                                       nullptr};
    if (patch) {
        (void)CheckSoundGraphPatch(input, env.allocator, diagnostics);
    } else {
        (void)CompileSoundGraph(input, env.allocator, diagnostics);
    }

    Array<uint32> codes(env.allocator);
    for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
        if (each.severity == nodegraph::GraphDiagnosticSeverity::Error &&
            !codes.TryPushBack(each.code)) {
            platform::Fatal("Sound graph promote test errors were not listed");
        }
    }

    return codes;
}

usize CountCode(const Array<uint32>& codes, uint32 code) noexcept {
    usize count = 0;
    for (const uint32 each : codes) {
        count += each == code ? 1 : 0;
    }

    return count;
}

// after에 before보다 많아진 오류가 있는지다.
bool HasNewError(const Array<uint32>& before, const Array<uint32>& after) noexcept {
    for (const uint32 code : after) {
        if (CountCode(after, code) > CountCode(before, code)) {
            return true;
        }
    }

    return false;
}

// 스펙의 표다: 그 방향과 타입의 핀을 올릴 수 있는지.
bool IsPromotable(SoundGraphPromotion promotion, SoundPinType type, PinDirection direction,
                  bool patch) noexcept {
    const bool input = direction == PinDirection::Input;
    switch (promotion) {
    case SoundGraphPromotion::Input:
        return input && (patch || type != SoundPinType::Audio);
    case SoundGraphPromotion::Output:
        return !input && (patch || type == SoundPinType::Float || type == SoundPinType::Int ||
                          type == SoundPinType::Bool || type == SoundPinType::Time ||
                          type == SoundPinType::String || type == SoundPinType::Trigger);
    case SoundGraphPromotion::Variable:
        return type != SoundPinType::WaveTable;
    default:
        return input && type != SoundPinType::WaveTable;
    }
}

constexpr uint32 ComparedBlocks = 4;

// 문서를 컴파일해 첫 블록들의 표본을 모은다. 실패하면 비어 있다.
Array<float> Render(SoundDocument& document) noexcept {
    Allocator& allocator = document.env.allocator;
    Array<float> samples(allocator);
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    auto compiled = document.Compile(diagnostics, {});
    if (!compiled) {
        return samples;
    }

    auto made =
        SoundGraphInstance::TryCreate(Move(compiled.Value()), SoundNodeEnvironment{}, allocator);
    if (!made) {
        return samples;
    }

    for (uint32 block = 0; block < ComparedBlocks; ++block) {
        made.Value()->RenderBlock();
        if (!samples.TryAppend(
                Span<const float>(&made.Value()->Output(0)[0], SoundGraphBlockFrames))) {
            platform::Fatal("Sound graph promote test samples were not kept");
        }
    }

    return samples;
}

bool SameSamples(const Array<float>& left, const Array<float>& right) noexcept {
    if (left.Size() != right.Size() || left.IsEmpty()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (left[at] != right[at]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 노드 종류마다 핀마다: 스펙의 표대로 올릴 수 있고, 올리면 그 핀에 맞는 종류의 노드가 이어지고 새
// 컴파일 오류가 없으며, 되돌리기 한 번에 돌아온다. 전체 올리기도 새 오류를 만들지 않는다.
TEST(SoundGraphPromote_EveryPin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    uint32 promoted = 0;
    uint32 refused = 0;
    for (const bool patch : {false, true}) {
        for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
            const bool sourceOnly =
                type.role == SoundDocumentRole::OnPlay || type.role == SoundDocumentRole::StartTime;
            if (type.role == SoundDocumentRole::Patch || (patch ? sourceOnly : type.patchOnly)) {
                continue;
            }

            SoundDocument document(env);
            // 출력이 없는 문서는 노드를 보기 전에 실패하므로 출력도 둔다.
            if (type.role != SoundDocumentRole::Output) {
                (void)document.Add("Sound.Output.Mono");
            }

            const Guid node = AddReadyNode(document, type);
            PromoteScene scene(document);
            REQUIRE(scene.ready);
            const usize nodeCount = document.Graph(SoundMainGraphId).nodes.Size();
            const Array<uint32> before = ErrorCodes(document, patch);
            const nodegraph::GraphReadView view = scene.mutator.View();
            nodegraph::PinList pins(env.allocator);
            REQUIRE(
                view.CollectPins(*view.FindGraph(SoundMainGraphId), *document.Find(node), pins));
            for (const nodegraph::PinDescriptor& pin : pins.View()) {
                const SoundGraphPinRef at{SoundMainGraphId, node, pin.key, pin.direction};
                // Patch의 출력 노드 On Finished는 이을 수 없다(컴파일 오류 SourceOnlyNode).
                const bool sourcePin = patch && type.role == SoundDocumentRole::Output &&
                                       pin.key == env.Intern(SoundOutputFinishedPinName);
                for (const SoundGraphPromotion promotion : Promotions) {
                    const bool can = scene.Can(at, promotion, patch);
                    CHECK(can == (!sourcePin &&
                                  IsPromotable(promotion, static_cast<SoundPinType>(pin.type),
                                               pin.direction, patch)));
                    const nodegraph::GraphNode* made = scene.Promote(at, promotion, patch);
                    CHECK((made != nullptr) == can);
                    if (made == nullptr) {
                        ++refused;
                        continue;
                    }

                    ++promoted;
                    const SoundDocumentNodeType* role = env.catalog.Find(made->type);
                    CHECK(role != nullptr &&
                          role->valueType == static_cast<SoundPinType>(pin.type));
                    CHECK(role != nullptr && (patch || !role->patchOnly));
                    CHECK(scene.Joined(at) == made->id);
                    CHECK(!HasNewError(before, ErrorCodes(document, patch)));
                    REQUIRE(scene.Undo());
                    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == nodeCount);
                }
            }

            Array<Guid> created(env.allocator);
            const Guid nodes[] = {node};
            REQUIRE(scene.PromoteAll(nodes, false, created, patch));
            CHECK(!HasNewError(before, ErrorCodes(document, patch)));
        }
    }

    CHECK(promoted > 0 && refused > 0);
}

// 핀에 저장한 값은 타입의 칸만 새 입력과 변수의 기본값이 된다. 핀의 값은 그대로 남는다.
TEST(SoundGraphPromote_MovesStoredValue) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    uint32 checked = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.role != SoundDocumentRole::VariableSet || type.valueType == SoundPinType::Audio ||
            type.valueType == SoundPinType::Trigger) {
            continue;
        }

        SoundDocument document(env);
        const Guid node = document.Add(type.type, NamedVariable(env, "Own", 0.0f));
        SoundPinValue value(env.objects.ObjectAllocator());
        FillValue(value, env.objects.ObjectAllocator());
        document.SetValue(node, SoundVariableValuePinName, value);
        PromoteScene scene(document);
        REQUIRE(scene.ready);
        const SoundGraphPinRef pin = PinOf(env, node, SoundVariableValuePinName);
        const nodegraph::GraphNode* input = scene.Promote(pin, SoundGraphPromotion::Input);
        REQUIRE(input != nullptr);
        SoundGraphInputProperties loaded(env.objects.ObjectAllocator());
        REQUIRE(scene.Load(*input, loaded));
        CHECK(HoldsOnly(loaded, type.valueType));
        CHECK(document.Find(node)->inputDefaults.Size() == 1);
        REQUIRE(scene.Undo());

        const nodegraph::GraphNode* variable = scene.Promote(pin, SoundGraphPromotion::Variable);
        REQUIRE(variable != nullptr);
        SoundVariableProperties held(env.objects.ObjectAllocator());
        REQUIRE(scene.Load(*variable, held));
        CHECK(HoldsOnly(held, type.valueType));
        ++checked;
    }

    CHECK(checked >= 8);
}

// 이어지지 않은 핀 하나를 올리면 소리가 그대로다. 저장 값이 있을 때와 설명의 기본값을 쓸 때를 본다.
TEST(SoundGraphPromote_KeepsSound) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    for (const bool stored : {false, true}) {
        SoundDocument document(env);
        const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
        const Guid gain = document.Add("Sound.Gain");
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(source, "Value", gain, "In");
        document.Connect(gain, "Out", output, "Out 0");
        if (stored) {
            SoundPinValue value(env.objects.ObjectAllocator());
            value.floatValue = PromoteFloat;
            document.SetValue(gain, "Gain", value);
        }

        PromoteScene scene(document);
        REQUIRE(scene.ready);
        const Array<float> before = Render(document);
        for (const SoundGraphPromotion promotion :
             {SoundGraphPromotion::Input, SoundGraphPromotion::Variable,
              SoundGraphPromotion::DeferredVariable}) {
            REQUIRE(scene.Promote(PinOf(env, gain, "Gain"), promotion) != nullptr);
            CHECK(SameSamples(before, Render(document)));
            REQUIRE(scene.Undo());
        }

        // 출력을 올려도 원래 소리는 그대로다.
        REQUIRE(scene.Promote(PinOf(env, gain, "Out", PinDirection::Output),
                              SoundGraphPromotion::Variable) != nullptr);
        CHECK(SameSamples(before, Render(document)));
    }
}

// 저장 값이 없으면 노드 설명의 기본값이다. 새 이름은 핀 이름이고 자리는 노드의 왼쪽이다.
TEST(SoundGraphPromote_UsesDescribedDefault) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    PromoteScene scene(document);
    REQUIRE(scene.ready);
    const nodegraph::GraphNode* input =
        scene.Promote(PinOf(env, player, "Loop Duration"), SoundGraphPromotion::Input);
    REQUIRE(input != nullptr);
    SoundGraphInputProperties loaded(env.objects.ObjectAllocator());
    REQUIRE(scene.Load(*input, loaded));
    CHECK(loaded.timeValue == -1.0);
    CHECK(loaded.name.View() == "Loop Duration");
    CHECK(scene.PositionOf(input->id).x < 0.0f);
    const nodegraph::GraphNode* output = scene.Promote(
        PinOf(env, player, "Playback Time", PinDirection::Output), SoundGraphPromotion::Output);
    REQUIRE(output != nullptr);
    CHECK(scene.NameOf(*output) == "Playback Time");
    CHECK(scene.PositionOf(output->id).x > 0.0f);
}

// Patch 노드의 핀은 Patch의 기본값을 가져온다. clip과 배열도 옮긴다.
TEST(SoundGraphPromote_TakesPatchDefaults) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    constexpr StringView Types[] = {"Sound.Input.Float", "Sound.Input.Clip",
                                    "Sound.Input.ClipArray", "Sound.Input.String"};
    constexpr SoundPinType Values[] = {SoundPinType::Float, SoundPinType::Clip,
                                       SoundPinType::ClipArray, SoundPinType::String};
    constexpr StringView Names[] = {"A", "B", "C", "D"};
    for (usize at = 0; at < 4; ++at) {
        SoundGraphInputProperties properties(env.objects.ObjectAllocator());
        SoundPinValue value(env.objects.ObjectAllocator());
        FillValue(value, env.objects.ObjectAllocator());
        MoveSoundValue(Values[at], value, properties);
        REQUIRE(properties.name.TryAssign(Names[at]));
        (void)patch.Add(Types[at], env.Save(properties));
    }

    REQUIRE(patch.ready);
    SoundGraphPatchSources patches(env.allocator);
    REQUIRE(patches.Add(PromotePatchId, "Defaults", patch.document));
    SoundDocument document(env);
    SoundPatchProperties called(env.objects.ObjectAllocator());
    called.patch = AssetId{PromotePatchId};
    const Guid call = document.Add("Sound.Patch", env.Save(called));
    PromoteScene scene(document);
    REQUIRE(scene.ready);
    SoundPatchRefreshResult result;
    const auto refresh = [&](const SoundGraphMemberEditContext& context,
                             nodegraph::GraphCommandList& list) noexcept {
        return RefreshSoundGraphPatchNodes(context.view, patches, env.catalog, env.names,
                                           env.objects, context.access, env.allocator, list, result)
            .IsOk();
    };
    REQUIRE(scene.Run(refresh));
    CHECK(result.updated == 1);
    REQUIRE(scene.Run(refresh));
    CHECK(result.unchanged == 1 && scene.commands == 0);
    for (usize at = 0; at < 4; ++at) {
        const nodegraph::GraphNode* input =
            scene.Promote(PinOf(env, call, Names[at]), SoundGraphPromotion::Input);
        REQUIRE(input != nullptr);
        SoundGraphInputProperties loaded(env.objects.ObjectAllocator());
        REQUIRE(scene.Load(*input, loaded));
        CHECK(HoldsOnly(loaded, Values[at]));
        CHECK(loaded.name.View() == Names[at]);
    }
}

// 이름이 겹치거나 Patch 채널 핀 이름이면 새로 짓는다. 변수는 입력과 이름이 겹쳐도 된다. 이어진 핀은
// 새 노드로 바뀌고 되돌리면 돌아온다.
TEST(SoundGraphPromote_NamesAndConnectedPin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid level = document.AddInput("Sound.Input.Float", "gain", 1.0f);
    const Guid gain = document.Add("Sound.Gain");
    document.Connect(level, "Value", gain, "Gain");
    PromoteScene scene(document);
    REQUIRE(scene.ready);
    const SoundGraphPinRef pin = PinOf(env, gain, "Gain");
    const nodegraph::GraphNode* variable = scene.Promote(pin, SoundGraphPromotion::Variable);
    REQUIRE(variable != nullptr);
    CHECK(scene.NameOf(*variable) == "Gain");
    CHECK(scene.Joined(pin) == variable->id);
    REQUIRE(scene.Undo());
    CHECK(scene.Joined(pin) == level);
    const nodegraph::GraphNode* input = scene.Promote(pin, SoundGraphPromotion::Input);
    REQUIRE(input != nullptr);
    CHECK(scene.NameOf(*input) == "Gain_1");
    CHECK(scene.Joined(pin) == input->id);

    // Patch의 출력 노드 핀 이름은 채널 핀 이름이다.
    SoundDocument patch(env);
    const Guid output = patch.Add("Sound.Output.Mono");
    PromoteScene inner(patch);
    REQUIRE(inner.ready);
    const nodegraph::GraphNode* channel =
        inner.Promote(PinOf(env, output, "Out 0"), SoundGraphPromotion::Input, true);
    REQUIRE(channel != nullptr);
    CHECK(inner.NameOf(*channel) == "Out 0_1");
    CHECK(ErrorCodes(patch, true).IsEmpty());
}

// 고른 노드 전체: 이어지지 않은 핀만 올린다. 함께 쓰면 이름과 타입이 같은 핀이 입력 하나를 나눠
// 갖고 기본값은 첫 핀의 것이다. 되돌리기 한 번이다.
TEST(SoundGraphPromote_AllInputs) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid source = document.AddInput("Sound.Input.Float", "Source", 1.0f);
    const Guid first = document.Add("Sound.Multiply.Float");
    const Guid second = document.Add("Sound.Multiply.Float");
    const Guid output = document.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    document.Connect(source, "Value", first, "A");
    document.Connect(first, "Out", output, "Value");
    SoundPinValue value(env.objects.ObjectAllocator());
    value.floatValue = PromoteFloat;
    document.SetValue(first, "B", value);
    PromoteScene scene(document);
    REQUIRE(scene.ready);
    const Guid nodes[] = {first, second, output, source};
    CHECK(scene.Promotable(nodes) == 2);
    CHECK(scene.Promotable(Span<const Guid>(nodes + 2, 2)) == 0);

    const usize before = document.Graph(SoundMainGraphId).nodes.Size();
    Array<Guid> created(env.allocator);
    REQUIRE(scene.PromoteAll(nodes, false, created));
    CHECK(created.Size() == 3);
    CHECK(scene.Joined(PinOf(env, first, "A")) == source);
    // 한 노드의 입력들은 아래로 차례로 놓인다.
    CHECK(scene.PositionOf(created[1]).y == 0.0f && scene.PositionOf(created[2]).y > 0.0f);
    REQUIRE(scene.Undo());
    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == before);

    REQUIRE(scene.PromoteAll(nodes, true, created));
    REQUIRE(created.Size() == 2);
    const Guid shared = scene.Joined(PinOf(env, first, "B"));
    CHECK(shared == created[0] && scene.Joined(PinOf(env, second, "B")) == shared);
    SoundGraphInputProperties loaded(env.objects.ObjectAllocator());
    REQUIRE(document.Find(shared) != nullptr && scene.Load(*document.Find(shared), loaded));
    CHECK(loaded.floatValue == PromoteFloat);
    CHECK(scene.Promotable(nodes) == 0);
    REQUIRE(scene.PromoteAll(nodes, true, created));
    CHECK(created.IsEmpty() && scene.commands == 0);
}

} // namespace sound_graph_promote_tests_file
