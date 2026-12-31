#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeForm.h>
#include <GraphView/GraphNodeStyle.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 핀 줄 하나의 배치 입력이다(측정한 글자·편집기 크기 — 그래프 단위).
struct GraphPinRowInput {
    // 이름 글자 크기다(이름 없는 핀은 0 — 그림–이름 간격은 남는다).
    Vec2 labelSize{};
    // 기본값 편집기 크기다(NG5e — 없으면 0).
    Vec2 editorSize{};
    nodegraph::PinKind kind = nodegraph::PinKind::Data;
    // 노드 가운데 쪽에 두는 안쪽 핀들의 크기다(11.4.19절 — 없으면 0).
    Vec2 innerSize{};
};

// 노드 하나의 배치 입력이다.
struct GraphNodeLayoutInput {
    Vec2 titleSize{};
    // 제목 아래 설명 줄의 글자 크기다(없으면 0).
    Vec2 titleDetailsSize{};
    Span<const GraphPinRowInput> inputs;
    Span<const GraphPinRowInput> outputs;
    // 비활성 띠·오류 줄 글자 크기다(없으면 0).
    Vec2 bannerSize{};
    Vec2 errorSize{};
    // 고급 핀 화살표 줄을 둘지다.
    bool advancedArrow = false;
    // 제목 오른쪽에 본문을 접는 화살표를 둘지다(11.4.17절).
    bool bodyArrow = false;
    // 그 왼쪽에 눈 단추를 둘지다(bodyArrow가 없으면 보지 않는다).
    bool previewButton = false;
    // 그 왼쪽에 메뉴 단추를 둘지다(bodyArrow와 따로 본다 — 11.4.18절).
    bool menuButton = false;
    // 다시 그 왼쪽에 하위 그래프 안의 진단 그림을 둘지다(11.4.20절 GD-V159).
    bool nestedIssue = false;
    // 핀을 더하는 단추의 글자 크기다(0이면 단추 없음).
    Vec2 addInputSize{};
    Vec2 addOutputSize{};
    // 펼친 본문의 크기다(0이면 본문 없음).
    Vec2 bodySize{};
    // 실행 칸의 크기다(11.4.24절 — 0이면 없음). 상자 노드만 본다.
    Vec2 liveSize{};
    // 재경유 점인지다(11.4.15절 GD-V121). 크기는 rerouteSize이고 모든 핀이 가운데 한 점에 모인다.
    // 제목·이름·편집기·띠·화살표는 보지 않는다.
    bool reroute = false;
    // 꼴이다(11.4.23절). 테두리 노드는 제목·아이콘·띠·오류 줄·진단 그림만, 연결 노드는 오류
    // 줄·진단 그림만 본다.
    GraphNodeForm form = GraphNodeForm::Box;
    // 테두리 노드의 모서리와 제목 앞 아이콘이 있는지다.
    float cornerRadius = 0.0f;
    bool icon = false;
};

// 핀 줄 하나의 배치 결과다(노드 로컬 = 그래프 단위).
struct GraphPinRowLayout {
    // 줄 전체(slot 여백 포함)다.
    Box2<float> slot;
    // 핀 위젯 상자다(slot 여백 제외 — 핀 적중 상자, UE SGraphPin geometry).
    Box2<float> widget;
    Box2<float> icon;
    Box2<float> label;
    Box2<float> editor;
    // 연결선 끝점이다(핀 그림 바깥 가장자리 세로 중앙 — 내린 줄이면 첫 줄 가운데).
    Vec2 endpoint{};
    // 안쪽 핀들의 상자다(없으면 크기 0). 두 열의 경계에 붙는다.
    Box2<float> inner;
    // 편집기를 이름 아래 줄로 내렸는지다(11.4.7절 GD-V53).
    bool wrapped = false;
};

// 핀을 더하는 단추 하나의 배치 결과다(노드 로컬 = 그래프 단위). 누르는 상자와 그 안의 그림·글자다.
struct GraphAddPinLayout {
    bool isShown = false;
    Box2<float> box;
    Box2<float> icon;
    Box2<float> label;
};

// 노드 하나의 배치 결과다(노드 로컬 = 그래프 단위). 비어 있는 줄(띠·오류·화살표)은 has 값이
// 거짓이다.
struct GraphNodeLayout {
    explicit GraphNodeLayout(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    Vec2 size{};
    // 노드 바깥 모서리의 반지름이다.
    float cornerRadius = 0.0f;
    // 테두리 노드의 본문이다. 이 밖은 끌어 잇는 테두리다. 다른 꼴이면 비었다.
    Box2<float> inside;
    // 테두리 노드의 제목 앞 아이콘이나 연결 노드의 그림이다.
    bool hasIcon = false;
    Box2<float> icon;
    // 제목 색 칸과 제목 글자 자리다.
    Box2<float> title;
    Box2<float> titleText;
    // 설명 줄 글자 자리다(없으면 제목 글자 아래의 빈 칸).
    Box2<float> titleDetails;
    // 핀 영역(제목 아래부터 핀 줄과 위아래 여백까지 — 노드 폭 전체)과 입력·출력 열 경계 x다(MEG2 —
    // 출력 열은 출력 줄 내용의 최대 폭으로 오른쪽에 붙고 남는 폭은 입력 열이 갖는다). 출력 핀이
    // 없으면 경계는 노드 폭(입력 열만), 입력 핀이 없고 출력 핀이 있으면 0(출력 열만)이다.
    Box2<float> pinArea;
    float columnSplit = 0.0f;
    Array<GraphPinRowLayout> inputs;
    Array<GraphPinRowLayout> outputs;
    bool hasBanner = false;
    Box2<float> banner;
    bool hasError = false;
    Box2<float> error;
    bool hasAdvancedArrow = false;
    Box2<float> advancedArrow;
    bool hasBodyArrow = false;
    Box2<float> bodyArrow;
    bool hasPreviewButton = false;
    Box2<float> previewButton;
    bool hasMenuButton = false;
    Box2<float> menuButton;
    // 그림의 상자다(누르는 단추가 아니다).
    bool hasNestedIssue = false;
    Box2<float> nestedIssue;
    GraphAddPinLayout addInput;
    GraphAddPinLayout addOutput;
    bool hasBody = false;
    Box2<float> body;
    bool hasLive = false;
    Box2<float> live;
};

// 노드 기본 시각의 배치를 계산한다(Docs/Design/NodeGraph 11.4절 NG5b — UE SGraphNode·SGraphPin
// 배치식, 11.4.10절 ME0). 위에서 아래로 제목, 핀 영역(왼쪽 열 입력·오른쪽 열 출력), 비활성 띠, 오류
// 줄, 고급 화살표 줄이다. 핀 줄 높이 = max(pinRowMinHeight, slot 위 + 안쪽 + max(그림, 이름,
// 편집기) + 안쪽 + slot 아래)이고 핀 위젯은 줄 안 세로 가운데다. 노드 폭 = max(minNodeWidth, 제목,
// 입력 열 + 출력 열, 띠·오류·화살표). 끝점은 입력 x = slot 왼쪽 + 안쪽, 출력 x = 폭 − slot 오른쪽 −
// 안쪽이다. LOD와 무관하다(GD-V6). 이름 + 간격 + 편집기 폭이 pinValueWrapWidth를
// 넘으면 편집기를 이름 아래 줄(이름 왼쪽에 맞춤, 간격 pinValueWrapGap)로 내리고 그림·이름·끝점은 첫
// 줄 가운데다(11.4.7절 GD-V53).
//
// 본문(bodySize)은 핀 줄이 적은 열의 핀 아래에 붙고, 두 열의 줄 수가 같으면 핀 영역 아래에 온다
// (ChooseGraphNodeBodySide). 본문이 있는 열은 본문 폭보다 좁지 않다. 제목 화살표는 제목 줄의
// 오른쪽 끝, 세로 가운데다. 눈 단추는 그 왼쪽에, 메뉴 단추는 다시 그 왼쪽에 붙는다. 하위 그래프
// 안의 진단 그림은 그 단추들의 왼쪽 자리 가운데에 있다.
//
// 실행 칸(liveSize)은 핀과 본문의 아래, 띠의 위에 온다. 폭은 노드의 폭이고 노드는 그 폭보다 좁지
// 않다.
//
// 안쪽 핀(innerSize)은 핀 위젯과 같은 줄에서 노드 가운데 쪽에 있고, 줄마다 같은 자리에서 끝난다.
// 줄은 안쪽 핀보다 낮지 않다. 안쪽 핀은 핀 적중 상자(widget)에 들지 않는다.
//
// 핀을 더하는 단추는 그 열의 마지막 핀 줄 아래, 본문 위에 한 줄을 차지한다. 그림은 핀 그림과 세로로
// 맞는다.
//
// 테두리 노드(11.4.23절 GD-V168)는 테두리 안에 아이콘·제목 한 줄과 띠·오류 줄이 있다. 핀의 상자는
// 노드 전체이고 끝점은 입력이 왼쪽, 출력이 오른쪽 가운데다. 모서리는 줄이 하나일 때 높이의 절반을
// 넘지 않는다. 연결 노드는 크기가 linkNodeSize로 고정이고 끝점이 가운데다. 오류 줄은 재경유처럼
// 아래에 붙는다.
//
// 재경유 점이면 노드 크기가 rerouteSize로 고정이고 핀 그림·끝점이 그 가운데다. 오류 줄은 노드 상자
// 아래에 가운데로 붙는다(노드 크기에 들지 않는다).
//
// 사용 예:
//   GraphNodeLayout layout(allocator);
//   if (auto laid = ComputeGraphNodeLayout(style, input, layout); !laid) { return laid; }
//   const Vec2 wireStart = nodePosition + layout.outputs[0].endpoint;
//
// 오류: 음수·비유한 크기와 모서리 InvalidArgument, 한쪽 핀 줄이 MaxPinsPerNode를 넘으면
// CapacityExceeded, 할당 실패(out은 비워진 채일 수 있다).
ROCKS_GRAPHVIEW_API Result<void> ComputeGraphNodeLayout(const GraphNodeStyle& style,
                                                        const GraphNodeLayoutInput& input,
                                                        GraphNodeLayout& out) noexcept;

} // namespace rocks::editor
