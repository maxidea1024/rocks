#include "NodeGraphMutatorTestSupport.h"

#include <NodeGraph/GraphConnectCheck.h>

// 연결 미리 판정 시험이다(Docs/Design/NodeGraph 11.4절 NG5d GD-V25): 막힘 종류, schema 판정
// 전달(바꾸기·변환·Deny)과 기본 판정, 변환 노드 종류 검사, 끝 순서 무관, 그리고 표본 그래프의 모든
// 핀 쌍에서 허용 여부가 mutator Connect 결과와 같음.
using namespace rocks;
namespace node_graph_connect_check_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

namespace {

ConnectEnd Out(Guid node, Name pin) noexcept {
    return ConnectEnd{PinRef{node, pin}, PinDirection::Output};
}

ConnectEnd In(Guid node, Name pin) noexcept {
    return ConnectEnd{PinRef{node, pin}, PinDirection::Input};
}

// 표본 Main 그래프에서 판정한다(실패면 비었다).
Optional<ConnectCheck> Check(MutatorEnv& m, const ConnectEnd& first,
                             const ConnectEnd& second) noexcept {
    const GraphReadView view(m.sample.document, m.env.registry);
    auto checked = CheckConnection(view, SampleMain, first, second, m.env.allocator);
    if (!checked) {
        return {};
    }

    return checked.Value();
}

bool Blocked(MutatorEnv& m, const ConnectEnd& first, const ConnectEnd& second,
             ConnectBlock block) noexcept {
    const Optional<ConnectCheck> check = Check(m, first, second);
    return check && check->block == block && !check->Allowed() &&
           check->verdict.action == ConnectAction::Deny;
}

// 입력 핀이 차서 막혔고, 자리가 있으면 할 판정이 action이다.
bool PinFull(MutatorEnv& m, const ConnectEnd& first, const ConnectEnd& second,
             ConnectAction action) noexcept {
    const Optional<ConnectCheck> check = Check(m, first, second);
    return check && check->block == ConnectBlock::EdgeLimit && !check->Allowed() &&
           check->verdict.action == action;
}

bool Verdict(MutatorEnv& m, const ConnectEnd& first, const ConnectEnd& second,
             ConnectAction action) noexcept {
    const Optional<ConnectCheck> check = Check(m, first, second);
    return check && check->block == ConnectBlock::None && check->verdict.action == action;
}

// 표본 Main 그래프의 (노드, 핀 서술) 끝 목록이다(핀 목록을 아는 노드만).
struct PinEndEntry {
    ConnectEnd end;
};

bool CollectPinEnds(MutatorEnv& m, Array<PinEndEntry>& out) noexcept {
    const GraphReadView view(m.sample.document, m.env.registry);
    const Graph* main = view.FindGraph(SampleMain);
    if (main == nullptr) {
        return false;
    }

    PinList pins(m.env.allocator);
    for (const GraphNode& node : main->nodes) {
        if (!view.CollectPins(*main, node, pins)) {
            continue;
        }

        for (const PinDescriptor& pin : pins.View()) {
            if (!out.TryPushBack(
                    PinEndEntry{ConnectEnd{PinRef{node.id, pin.key}, pin.direction}})) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(NodeGraph_ConnectCheckBlocks) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);

    // 방향이 같으면 막힌다(입력끼리·출력끼리). edge는 첫 끝을 from으로 둔다.
    CHECK(Blocked(m, In(SampleAdd, env.pinA), In(SampleDefaults, env.pinA),
                  ConnectBlock::SameDirection));
    CHECK(Blocked(m, Out(SampleParamA, env.pinValue), Out(SampleParamB, env.pinValue),
                  ConnectBlock::SameDirection));
    const Optional<ConnectCheck> same =
        Check(m, In(SampleAdd, env.pinA), In(SampleDefaults, env.pinA));
    REQUIRE(same);
    CHECK(same->edge.fromNode == SampleAdd);

    // 끝을 못 찾음: 없는 노드·없는 핀·다른 방향 핀·핀 목록을 모르는 노드·없는 그래프.
    CHECK(Blocked(m, Out(Id(99), env.pinValue), In(SampleAdd, env.pinA), ConnectBlock::MissingEnd));
    CHECK(Blocked(m, Out(SampleParamA, env.pinOther), In(SampleDefaults, env.pinA),
                  ConnectBlock::MissingEnd));
    CHECK(Blocked(m, Out(SampleAdd, env.pinA), In(SampleDefaults, env.pinA),
                  ConnectBlock::MissingEnd));
    CHECK(Blocked(m, Out(SampleParamA, env.pinValue), In(SampleUnknown, env.pinA),
                  ConnectBlock::MissingEnd));
    CHECK(Blocked(m, Out(SampleParamA, env.pinValue), In(SampleAdd, env.pinGone),
                  ConnectBlock::MissingEnd));
    {
        const GraphReadView view(m.sample.document, env.registry);
        auto missing = CheckConnection(view, Id(98), Out(SampleParamA, env.pinValue),
                                       In(SampleAdd, env.pinA), env.allocator);
        REQUIRE(missing);
        CHECK(missing.Value().block == ConnectBlock::MissingEnd);
    }

    // 이미 있는 간선·재경유 순환(재경유 자기 자신)·간선 한도(판정 Make인데 찬 입력).
    CHECK(Blocked(m, Out(SampleParamA, env.pinValue), In(SampleAdd, env.pinA),
                  ConnectBlock::EdgeExists));
    CHECK(Blocked(m, Out(SampleReroute, env.pinOut), In(SampleReroute, env.pinIn),
                  ConnectBlock::RerouteCycle));
    env.schema.connect = TestConnect::AlwaysMake;
    CHECK(PinFull(m, Out(SampleParamA, env.pinValue), In(SampleDefaults, env.pinB),
                  ConnectAction::Make));
    env.schema.connect = TestConnect::Default;
}

TEST(NodeGraph_ConnectCheckVerdicts) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);

    // 기본 판정: 빈 입력은 Make, 찬 단일 입력은 바꾸기, 종류가 다르면 Deny(기본 조건 거짓).
    CHECK(Verdict(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectAction::Make));
    CHECK(Verdict(m, Out(SampleParamB, env.pinValue), In(SampleAdd, env.pinA),
                  ConnectAction::MakeReplacingInput));
    const Optional<ConnectCheck> flow =
        Check(m, Out(SampleSequence, env.pinThen), In(SampleDefaults, env.pinA));
    REQUIRE(flow);
    CHECK(flow->block == ConnectBlock::None);
    CHECK(flow->verdict.action == ConnectAction::Deny);
    CHECK(!flow->defaultCompatible);
    CHECK(!flow->Allowed());

    // 끝 순서는 상관없다(입력을 먼저 줘도 출력 → 입력 간선이다).
    const Optional<ConnectCheck> reversed =
        Check(m, In(SampleDefaults, env.pinA), Out(SampleParamB, env.pinValue));
    REQUIRE(reversed);
    CHECK(reversed->Allowed());
    CHECK(reversed->edge.fromNode == SampleParamB);
    CHECK(reversed->edge.fromPin == env.pinValue);
    CHECK(reversed->edge.toNode == SampleDefaults);
    CHECK(reversed->edge.toPin == env.pinA);
    CHECK(reversed->defaultCompatible);

    // schema 판정을 그대로 옮긴다(출력 바꾸기·변환·Deny).
    env.schema.connect = TestConnect::ReplaceOutput;
    CHECK(Verdict(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectAction::MakeReplacingOutput));
    env.schema.connect = TestConnect::Convert;
    env.schema.conversionType = env.typeConvert;
    const Optional<ConnectCheck> convert =
        Check(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA));
    REQUIRE(convert);
    CHECK(convert->verdict.action == ConnectAction::MakeWithConversion);
    CHECK(convert->verdict.conversionNodeType == env.typeConvert);
    env.schema.connect = TestConnect::Deny;
    const Optional<ConnectCheck> denied =
        Check(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA));
    REQUIRE(denied);
    CHECK(denied->verdict.action == ConnectAction::Deny);
    CHECK(denied->defaultCompatible);
    env.schema.connect = TestConnect::Default;
}

// 변환 판정은 변환 노드 종류를 mutator InsertConversion처럼 본다: 종류 없음·속성 struct 있음은
// ConversionInvalid, 문서에 이미 있는 SinglePerDocument 종류는 SinglePerDocument다. mutator도 같은
// 사유로 거부한다. 찬 단일 입력 핀은 바꿔 잇는다.
TEST(NodeGraph_ConnectCheckConversion) {
    TestEnv env;
    REQUIRE(env.ready);
    const PinDescriptor pins[] = {InputPin(env.pinIn, UnresolvedPinType, "In"),
                                  OutputPin(env.pinOut, UnresolvedPinType, "Out")};
    NodeTypeDescriptor single;
    single.type = env.Intern("Test.SingleConvert");
    single.staticPins = pins;
    single.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
    REQUIRE(env.registry.RegisterNodeType(env.domain, single, ModuleLease()));
    MutatorEnv m(env);
    REQUIRE(m.ready);
    env.schema.connect = TestConnect::Convert;
    const GraphEdge emptyInput = MakeEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA);
    const auto rejects = [&](GraphCommandReason reason) noexcept {
        GraphCommandList list(env.allocator);
        GraphCommandFailure failure;
        return list.Connect(SampleMain, emptyInput) && !m.Run(list, &failure) &&
               failure.reason == reason;
    };

    env.schema.conversionType = Name();
    CHECK(Blocked(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectBlock::ConversionInvalid));
    CHECK(rejects(GraphCommandReason::ConversionInvalid));
    env.schema.conversionType = env.typeParam;
    CHECK(Blocked(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectBlock::ConversionInvalid));
    CHECK(rejects(GraphCommandReason::ConversionInvalid));

    // 아직 문서에 없으면 이을 수 있고, 하나 생기면 SinglePerDocument다.
    env.schema.conversionType = single.type;
    CHECK(Verdict(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectAction::MakeWithConversion));
    GraphCommandList first(env.allocator);
    REQUIRE(first.AddNode(SampleCollapsed, MakeNode(env, Id(50), single.type),
                          MakeLayout(env, Id(50), 0, 0)));
    REQUIRE(m.Run(first));
    CHECK(Blocked(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA),
                  ConnectBlock::SinglePerDocument));
    CHECK(rejects(GraphCommandReason::SinglePerDocument));

    // 찬 단일 입력(Add.A)은 바꿔 잇는다고 알린다. 빈 입력이면 빼는 간선이 없다.
    env.schema.conversionType = env.typeConvert;
    const Optional<ConnectCheck> replacing =
        Check(m, Out(SampleParamB, env.pinValue), In(SampleAdd, env.pinA));
    REQUIRE(replacing);
    CHECK(replacing->Allowed() && replacing->replacesInput);
    CHECK(replacing->verdict.action == ConnectAction::MakeWithConversion);
    const Optional<ConnectCheck> empty =
        Check(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA));
    REQUIRE(empty);
    CHECK(empty->Allowed() && !empty->replacesInput);

    // 바꾸기 판정도 뺄 간선이 있을 때만이다. 끼우지 않는 판정은 찬 입력에서 막힌다.
    env.schema.connect = TestConnect::ReplaceBoth;
    CHECK(Check(m, Out(SampleParamB, env.pinValue), In(SampleAdd, env.pinA))->replacesInput);
    CHECK(!Check(m, Out(SampleParamB, env.pinValue), In(SampleDefaults, env.pinA))->replacesInput);
    env.schema.connect = TestConnect::AlwaysMake;
    CHECK(
        PinFull(m, Out(SampleParamB, env.pinValue), In(SampleAdd, env.pinA), ConnectAction::Make));
    CHECK(!Check(m, Out(SampleParamB, env.pinValue), In(SampleAdd, env.pinA))->replacesInput);
    env.schema.connect = TestConnect::Default;
}

// 표본 Main의 모든 끝 쌍에서 CheckConnection 허용 여부가 mutator Connect 성공과 같다(판정
// 모드마다 — 변환은 쓸 수 있는 종류와 없는 종류 둘).
TEST(NodeGraph_ConnectCheckMatchesMutator) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);
    Array<PinEndEntry> ends(env.allocator);
    REQUIRE(CollectPinEnds(m, ends));
    REQUIRE(ends.Size() > 10);

    struct ModeEntry {
        TestConnect mode;
        Name conversion;
    };

    const ModeEntry modes[] = {{TestConnect::Default, Name()},
                               {TestConnect::AlwaysMake, Name()},
                               {TestConnect::ReplaceOutput, Name()},
                               {TestConnect::ReplaceBoth, Name()},
                               {TestConnect::Convert, env.typeConvert},
                               {TestConnect::Convert, Name()},
                               {TestConnect::Deny, Name()}};
    usize allowedCount = 0;
    usize mismatches = 0;
    for (const ModeEntry& mode : modes) {
        env.schema.connect = mode.mode;
        env.schema.conversionType = mode.conversion;
        for (const PinEndEntry& first : ends) {
            for (const PinEndEntry& second : ends) {
                const Optional<ConnectCheck> check = Check(m, first.end, second.end);
                REQUIRE(check);
                if (first.end.direction == second.end.direction) {
                    CHECK(check->block == ConnectBlock::SameDirection);
                    continue;
                }

                GraphCommandList list(env.allocator);
                REQUIRE(list.Connect(SampleMain, check->edge));
                auto patch = m.Run(list);
                if (static_cast<bool>(patch) != check->Allowed()) {
                    ++mismatches;
                }

                if (patch) {
                    ++allowedCount;
                    REQUIRE(m.mutator.Undo(TestSource, patch.Value()));
                }
            }
        }
    }

    env.schema.connect = TestConnect::Default;
    CHECK(mismatches == 0);
    CHECK(allowedCount > 0);
}

} // namespace node_graph_connect_check_tests_file
