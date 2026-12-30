#include "../Private/GraphConnectFeedback.h"
#include "../Private/GraphGallerySchema.h"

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
using editor::GraphConnectLine;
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
    ConnectCheck replacing = Verdict(ConnectAction::MakeWithConversion);
    replacing.replacesInput = true;
    CHECK(Says(replacing, GraphConnectMessage::ConversionReplacing, GraphConnectIcon::Conversion,
               "Replace existing input connections through a conversion node"));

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
    Array<GraphConnectLine> rows(allocator);

    // 같은 문구는 한 줄이고 처음 나온 순서다. MissingEnd는 줄이 없다.
    const ConnectCheck checks[] = {Verdict(ConnectAction::Make), Blocked(ConnectBlock::MissingEnd),
                                   Verdict(ConnectAction::Deny, false),
                                   Verdict(ConnectAction::Make)};
    REQUIRE(BuildConnectFeedback(checks, true, false, nullptr, rows));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].message == GraphConnectMessage::Connect);
    CHECK(rows[0].text.SourcePattern() == "Connect");
    CHECK(rows[1].message == GraphConnectMessage::Incompatible);

    // 대상 핀이 있는데 판정이 없으면(시작 핀 자신) 줄이 없다 — 처리기가 있어도.
    REQUIRE(BuildConnectFeedback({}, true, true, nullptr, rows));
    CHECK(rows.IsEmpty());

    // 대상이 없으면 처리기가 있을 때만 "새 노드" 한 줄이다(판정은 보지 않는다).
    REQUIRE(BuildConnectFeedback(checks, false, true, nullptr, rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].message == GraphConnectMessage::PlaceNode);
    CHECK(rows[0].text.SourcePattern() == "Place a new node.");
    REQUIRE(BuildConnectFeedback(checks, false, false, nullptr, rows));
    CHECK(rows.IsEmpty());
}

TEST(GraphView_ConnectFeedbackDomainReason) {
    // 도메인 거부 사유(11.4.7절 GD-V50): schema 문구가 있으면 그 원문 줄, 없으면 근사 문구다.
    SystemAllocator allocator;
    editor::GraphGallerySchema schema;
    Array<GraphConnectLine> rows(allocator);
    ConnectCheck reasoned = Verdict(ConnectAction::Deny, false);
    reasoned.verdict.reasonCode = editor::GraphGalleryFlowMismatchReason;
    ConnectCheck unknown = Verdict(ConnectAction::Deny, true);
    unknown.verdict.reasonCode = 77;
    ConnectCheck sameNode = reasoned;
    sameNode.sameNode = true;
    const ConnectCheck checks[] = {reasoned, reasoned, unknown, sameNode};
    REQUIRE(BuildConnectFeedback(checks, true, false, &schema, rows));
    REQUIRE(rows.Size() == 3);
    // 같은 사유는 한 줄이다.
    CHECK(rows[0].message == GraphConnectMessage::DomainReason);
    CHECK(rows[0].reasonCode == editor::GraphGalleryFlowMismatchReason);
    CHECK(rows[0].text.SourcePattern() == "Flow pins only connect to flow pins");
    CHECK(ConnectMessageIcon(rows[0].message) == GraphConnectIcon::Denied);
    // schema가 모르는 사유는 근사 문구다.
    CHECK(rows[1].message == GraphConnectMessage::Denied);
    CHECK(rows[1].text.SourcePattern() == "Cannot connect these pins");
    // 같은 노드는 기본 규칙 문구가 앞선다.
    CHECK(rows[2].message == GraphConnectMessage::SameNode);

    // schema가 없으면 사유를 풀지 않는다.
    REQUIRE(
        BuildConnectFeedback(Span<const ConnectCheck>(&reasoned, 1), true, false, nullptr, rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].message == GraphConnectMessage::Incompatible);
}

} // namespace graph_connect_feedback_tests_file
