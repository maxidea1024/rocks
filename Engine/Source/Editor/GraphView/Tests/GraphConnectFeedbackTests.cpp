#include "../Private/GraphConnectFeedback.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 연결 drag 피드백 규칙 시험이다(Docs/Design/NodeGraph 11.4절 NG5d GD-V28 — UE
// FDragConnection::HoverTargetChanged): 판정·막힘마다 아이콘·문구, 같은 문구는 한 줄, 대상 없음과
// drop 처리기 유무.

using namespace rocks;

namespace graph_connect_feedback_tests_file {

using editor::BuildConnectFeedback;
using editor::ConnectMessageFor;
using editor::ConnectMessageIcon;
using editor::ConnectMessageText;
using editor::GraphConnectIcon;
using editor::GraphConnectMessage;
using nodegraph::ConnectAction;
using nodegraph::ConnectBlock;
using nodegraph::ConnectCheck;

namespace {

ConnectCheck Verdict(ConnectAction action, bool defaultCompatible = true) noexcept {
    ConnectCheck check;
    check.verdict.action = action;
    check.defaultCompatible = defaultCompatible;
    return check;
}

ConnectCheck Blocked(ConnectBlock block) noexcept {
    ConnectCheck check;
    check.block = block;
    return check;
}

bool Says(const ConnectCheck& check, GraphConnectMessage message, GraphConnectIcon icon,
          StringView text) noexcept {
    const Optional<GraphConnectMessage> found = ConnectMessageFor(check);
    return found && *found == message && ConnectMessageIcon(message) == icon &&
           ConnectMessageText(message).SourcePattern() == text;
}

} // namespace

TEST(GraphView_ConnectFeedbackMessages) {
    // 허용 판정은 성공 아이콘이다(Make는 UE 빈 문구 대신 "Connect" — 개선).
    CHECK(Says(Verdict(ConnectAction::Make), GraphConnectMessage::Connect,
               GraphConnectIcon::Allowed, "Connect"));
    CHECK(Says(Verdict(ConnectAction::MakeReplacingInput), GraphConnectMessage::ReplaceInput,
               GraphConnectIcon::Allowed, "Replace existing input connections"));
    CHECK(Says(Verdict(ConnectAction::MakeReplacingOutput), GraphConnectMessage::ReplaceOutput,
               GraphConnectIcon::Allowed, "Replace existing output connections"));
    CHECK(Says(Verdict(ConnectAction::MakeReplacingBoth), GraphConnectMessage::ReplaceBoth,
               GraphConnectIcon::Allowed, "Replace existing connections"));
    CHECK(Says(Verdict(ConnectAction::MakeWithConversion), GraphConnectMessage::Conversion,
               GraphConnectIcon::Conversion, "Connect through a conversion node"));

    // Deny 문구는 기본 판정 조건으로 가른다.
    CHECK(Says(Verdict(ConnectAction::Deny, false), GraphConnectMessage::Incompatible,
               GraphConnectIcon::Denied, "Pin types are not compatible"));
    CHECK(Says(Verdict(ConnectAction::Deny, true), GraphConnectMessage::Denied,
               GraphConnectIcon::Denied, "Cannot connect these pins"));

    ConnectCheck sameNode = Verdict(ConnectAction::Deny, true);
    sameNode.sameNode = true;
    CHECK(Says(sameNode, GraphConnectMessage::SameNode, GraphConnectIcon::Denied,
               "Both pins are on the same node"));

    // 막힘은 schema 판정보다 앞선다.
    CHECK(Says(Blocked(ConnectBlock::SameDirection), GraphConnectMessage::SameDirection,
               GraphConnectIcon::Denied, "Directions are not compatible"));
    CHECK(Says(Blocked(ConnectBlock::EdgeExists), GraphConnectMessage::AlreadyConnected,
               GraphConnectIcon::Denied, "Already connected"));
    CHECK(Says(Blocked(ConnectBlock::RerouteCycle), GraphConnectMessage::RerouteLoop,
               GraphConnectIcon::Denied, "Would create a reroute loop"));
    CHECK(Says(Blocked(ConnectBlock::EdgeLimit), GraphConnectMessage::EdgeLimit,
               GraphConnectIcon::Denied, "The pin accepts no more connections"));
    CHECK(Says(Blocked(ConnectBlock::ConversionInvalid), GraphConnectMessage::ConversionInvalid,
               GraphConnectIcon::Denied, "The conversion node type is not usable"));
    CHECK(Says(Blocked(ConnectBlock::SinglePerDocument), GraphConnectMessage::ConversionExists,
               GraphConnectIcon::Denied, "The conversion node already exists in this document"));
    CHECK(Says(Blocked(ConnectBlock::GraphFull), GraphConnectMessage::GraphFull,
               GraphConnectIcon::Denied, "The graph is full"));
    CHECK(!ConnectMessageFor(Blocked(ConnectBlock::MissingEnd)));

    CHECK(ConnectMessageIcon(GraphConnectMessage::PlaceNode) == GraphConnectIcon::PlaceNode);
    CHECK(ConnectMessageText(GraphConnectMessage::PlaceNode).SourcePattern() ==
          "Place a new node.");
}

TEST(GraphView_ConnectFeedbackRows) {
    SystemAllocator allocator;
    Array<GraphConnectMessage> rows(allocator);

    // 같은 문구는 한 줄이고 처음 나온 순서다. MissingEnd는 줄이 없다.
    const ConnectCheck checks[] = {Verdict(ConnectAction::Make), Blocked(ConnectBlock::MissingEnd),
                                   Verdict(ConnectAction::Deny, false),
                                   Verdict(ConnectAction::Make)};
    REQUIRE(BuildConnectFeedback(checks, true, false, rows));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0] == GraphConnectMessage::Connect);
    CHECK(rows[1] == GraphConnectMessage::Incompatible);

    // 대상 핀이 있는데 판정이 없으면(시작 핀 자신) 줄이 없다 — 처리기가 있어도.
    REQUIRE(BuildConnectFeedback({}, true, true, rows));
    CHECK(rows.IsEmpty());

    // 대상이 없으면 처리기가 있을 때만 "새 노드" 한 줄이다(판정은 보지 않는다).
    REQUIRE(BuildConnectFeedback(checks, false, true, rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0] == GraphConnectMessage::PlaceNode);
    REQUIRE(BuildConnectFeedback(checks, false, false, rows));
    CHECK(rows.IsEmpty());
}

} // namespace graph_connect_feedback_tests_file
