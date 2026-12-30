#include "NodeGraphTestSupport.h"

#include <NodeGraph/GraphPassThrough.h>
#include <NodeGraph/GraphSchema.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 통과 핀 시험이다(Docs/Design/NodeGraph 11.4.8절 NG5f2 GD-V73): 재경유는 입력·출력 한 쌍, Flow
// 입력·출력이 하나씩이면 그 쌍(Data 핀은 세지 않음), Flow 출력·입력이 둘이면 없음, Data만 있는
// 노드·등록되지 않은 종류는 없음, 서술의 비활성 통과 쌍은 쓰지 않음, schema hook이 덮어쓴 쌍과
// hook 오류.

using namespace rocks;

namespace graph_pass_through_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

constexpr Guid PassTwoOut = Id(60);
constexpr Guid PassTwoIn = Id(61);
constexpr Guid PassMixed = Id(62);

// Flow 출력이 둘인 종류(Branch 꼴)·Flow 입력이 둘인 종류·Flow 한 쌍과 Data 핀이 섞인 종류를
// 등록하고 표본 주 그래프에 하나씩 넣는다.
struct PassFixture {
    explicit PassFixture(TestEnv& testEnv) noexcept
        : env(testEnv), sample(testEnv), view(sample.document, testEnv.registry) {
        const Name pinElse = env.Intern("Else");
        const Name pinOther = env.Intern("Other");
        typeTwoOut = env.Intern("Test.TwoOut");
        typeTwoIn = env.Intern("Test.TwoIn");
        typeMixed = env.Intern("Test.Mixed");

        const PinDescriptor twoOutPins[] = {
            InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow),
            OutputPin(env.pinThen, TestFlowType, "Then", PinKind::Flow),
            OutputPin(pinElse, TestFlowType, "Else", PinKind::Flow)};
        NodeTypeDescriptor twoOut;
        twoOut.type = typeTwoOut;
        twoOut.staticPins = twoOutPins;

        const PinDescriptor twoInPins[] = {
            InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow),
            InputPin(pinOther, TestFlowType, "Other", PinKind::Flow),
            OutputPin(env.pinThen, TestFlowType, "Then", PinKind::Flow)};
        NodeTypeDescriptor twoIn;
        twoIn.type = typeTwoIn;
        twoIn.staticPins = twoInPins;

        const PinDescriptor mixedPins[] = {
            InputPin(env.pinA, TestFloatType, "A"),
            InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow),
            OutputPin(env.pinResult, TestFloatType, "Result"),
            OutputPin(env.pinThen, TestFlowType, "Then", PinKind::Flow)};
        NodeTypeDescriptor mixed;
        mixed.type = typeMixed;
        mixed.staticPins = mixedPins;

        ok = sample.ok && env.Register(twoOut) && env.Register(twoIn) && env.Register(mixed) &&
             sample.Main().nodes.TryPushBack(MakeNode(env, PassTwoOut, typeTwoOut)) &&
             sample.Main().nodes.TryPushBack(MakeNode(env, PassTwoIn, typeTwoIn)) &&
             sample.Main().nodes.TryPushBack(MakeNode(env, PassMixed, typeMixed));
    }

    const GraphNode& Node(Guid id) noexcept {
        for (const GraphNode& node : sample.Main().nodes) {
            if (node.id == id) {
                return node;
            }
        }

        ok = false;
        return sample.Main().nodes[0];
    }

    // 기본 규칙의 결과다(found가 거짓이면 out은 건드리지 않았어야 한다).
    Result<bool> Default(Guid id, PassThroughPair& out) noexcept {
        return DefaultPassThroughPins(view, sample.Main(), Node(id), env.allocator, out);
    }

    Result<bool> Hook(Guid id, PassThroughPair& out) noexcept {
        const GraphSchema* schema = env.registry.FindSchema(env.domain);
        if (schema == nullptr) {
            ok = false;
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        return schema->FindPassThroughPins(view, sample.Main(), Node(id), env.allocator, out);
    }

    TestEnv& env;
    Sample sample;
    GraphReadView view;
    Name typeTwoOut;
    Name typeTwoIn;
    Name typeMixed;
    bool ok = false;
};

bool SamePair(const PassThroughPair& pair, Name input, Name output) noexcept {
    return pair.input == input && pair.output == output;
}

TEST(NodeGraph_PassThroughRerouteAndFlowPair) {
    TestEnv env;
    REQUIRE(env.ready);
    PassFixture fixture(env);
    REQUIRE(fixture.ok);

    PassThroughPair pins;
    auto reroute = fixture.Default(SampleReroute, pins);
    REQUIRE(reroute);
    CHECK(reroute.Value());
    CHECK(SamePair(pins, env.pinIn, env.pinOut));

    pins = PassThroughPair{};
    auto sequence = fixture.Default(SampleSequence, pins);
    REQUIRE(sequence);
    CHECK(sequence.Value());
    CHECK(SamePair(pins, env.pinIn, env.pinThen));

    // Data 핀이 섞여도 Flow 한 쌍이면 그 쌍이다.
    pins = PassThroughPair{};
    auto mixed = fixture.Default(PassMixed, pins);
    REQUIRE(mixed);
    CHECK(mixed.Value());
    CHECK(SamePair(pins, env.pinIn, env.pinThen));
    CHECK(fixture.ok);
}

TEST(NodeGraph_PassThroughNoneCases) {
    TestEnv env;
    REQUIRE(env.ready);
    PassFixture fixture(env);
    REQUIRE(fixture.ok);

    // Flow 출력 둘(Branch 꼴)·Flow 입력 둘·Data만 있는 노드·등록되지 않은 종류는 없음이다. 서술의
    // 비활성 통과 쌍(Toggle In → Out)은 Delete and Reconnect가 쓰지 않는다.
    for (Guid id : {PassTwoOut, PassTwoIn, SampleAdd, SampleParamA, SampleUnknown, SampleToggle}) {
        PassThroughPair pins;
        auto found = fixture.Default(id, pins);
        REQUIRE(found);
        CHECK(!found.Value());
        CHECK(SamePair(pins, Name(), Name()));
    }

    CHECK(fixture.ok);
}

TEST(NodeGraph_PassThroughSchemaHook) {
    TestEnv env;
    REQUIRE(env.ready);
    PassFixture fixture(env);
    REQUIRE(fixture.ok);

    // 기본 hook은 기본 규칙과 같다.
    PassThroughPair pins;
    auto reroute = fixture.Hook(SampleReroute, pins);
    REQUIRE(reroute);
    CHECK(reroute.Value());
    CHECK(SamePair(pins, env.pinIn, env.pinOut));
    pins = PassThroughPair{};
    auto toggle = fixture.Hook(SampleToggle, pins);
    REQUIRE(toggle);
    CHECK(!toggle.Value());

    // 도메인이 덮어쓴 쌍을 쓴다(기본 규칙은 그대로 없음).
    env.schema.passThroughType = env.typeToggle;
    env.schema.passThroughPins = PassThroughPair{env.pinIn, env.pinOut};
    toggle = fixture.Hook(SampleToggle, pins);
    REQUIRE(toggle);
    CHECK(toggle.Value());
    CHECK(SamePair(pins, env.pinIn, env.pinOut));
    auto plain = fixture.Default(SampleToggle, pins);
    REQUIRE(plain);
    CHECK(!plain.Value());

    // hook 오류는 그대로 올라온다.
    env.schema.passThroughError = ErrorCode::OutOfMemory;
    auto failed = fixture.Hook(SampleReroute, pins);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    CHECK(fixture.ok);
}

} // namespace graph_pass_through_tests_file
