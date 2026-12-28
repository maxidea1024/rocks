#include "../Private/GraphViewIcons.h"
#include "GraphCanvasTestBench.h"
#include "GraphViewTestIconProbe.h"
#include "GraphViewTestLogs.h"

#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphPreviewWire.h>
#include <GraphView/GraphWireLook.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

// 핀 모양 처리기 시험이다(Docs/Design/NodeGraph 11.4.2절 개정 44): 숨은 핀(연결 있음·없음)과 그
// 선, 쓰이지 않는 핀의 색·값 편집기·선·미리보기 선, 이름·툴팁, 상태가 같으면 다시 채우지 않음.

using namespace rocks;

namespace graph_pin_presenter_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeContent;
using editor::GraphNodeElement;
using editor::GraphNodePinContent;
using editor::GraphPinPresentation;
using editor::GraphPinPresentationQuery;
using editor::GraphPinRef;
using editor::GraphPreviewWire;
using editor::GraphWireLook;
using editor::test::CanvasBench;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

namespace {

constexpr StringView RenamedPin = "Renamed";
constexpr StringView PinHint = "What this pin does";
constexpr LinearColor PresentedTitle{0.0f, 1.0f, 1.0f, 1.0f};

// Add 종류 노드의 핀 하나를 정한 모양으로 보인다.
class OnePinPresenter final : public editor::GraphPinPresenter {
public:
    OnePinPresenter(Name type, Name pin) noexcept : type_(type), pin_(pin) {
    }

    bool Update(const GraphReadView&, Guid) noexcept override {
        ++updates;
        const bool answer = changed;
        changed = false;
        return answer;
    }

    void Present(const GraphPinPresentationQuery& query,
                 GraphPinPresentation& out) const noexcept override {
        if (query.node.type == type_ && query.pin.key == pin_) {
            out.hidden = hidden;
            out.inactive = inactive;
            out.name = name.IsEmpty() ? Text() : Text::FromValue(name);
            out.unnamed = unnamed;
            out.toolTip = toolTip.IsEmpty() ? Text() : Text::FromValue(toolTip);
        }
    }

    Optional<LinearColor> TitleColor(const GraphNode& node) const noexcept override {
        return node.type == type_ ? title : Optional<LinearColor>();
    }

    Result<void> AdjustTitle(const GraphReadView&, const GraphNode& node,
                             GraphNodeTitle& out) const noexcept override {
        if (node.type != type_ || titleName.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto named = out.name.TryAssign(titleName); !named) {
            return named;
        }

        return out.details.TryAssign(titleDetails);
    }

    bool hidden = false;
    bool inactive = false;
    bool changed = false;
    bool unnamed = false;
    StringView name{};
    StringView toolTip{};
    // 비면 등록부의 색이다.
    Optional<LinearColor> title;
    // titleName이 비면 도메인의 제목 그대로다.
    StringView titleName{};
    StringView titleDetails{};
    uint32 updates = 0;

private:
    Name type_;
    Name pin_;
};

struct PresenterBench : CanvasBench {
    // Add 노드의 입력 A에 처리기를 건다.
    bool Start(const OnePinPresenter& look) noexcept {
        auto made = SharedPtr<OnePinPresenter>::TryMake(env.allocator, look);
        if (!made || !Make()) {
            return false;
        }

        presenter = made.Value();
        canvas->SetPinPresenter(presenter);
        return Paint();
    }

    // 처리기의 바깥 상태가 바뀌었다고 알리고 배치한다.
    bool Refresh(bool changed) noexcept {
        presenter->changed = changed;
        canvas->RefreshPinPresentation();
        return Paint();
    }

    const GraphNodePinContent* Input(Guid node, Name key) const noexcept {
        const GraphNodeElement* element = canvas->FindNodeElement(node);
        if (element == nullptr) {
            return nullptr;
        }

        for (const GraphNodePinContent& pin : element->Content().inputs) {
            if (pin.key == key) {
                return &pin;
            }
        }

        return nullptr;
    }

    GraphEdge AddEdge() const noexcept {
        return MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    }

    SharedPtr<OnePinPresenter> presenter;
};

// panel의 줄 이름에 word가 든 줄 수다.
usize RowsWith(const ui::MenuPanel& panel, StringView word) noexcept {
    usize count = 0;
    for (usize index = 0; index < panel.ChildCount(); ++index) {
        const ui::Element* child = panel.ChildAt(index);
        if (child != nullptr && child->IsA<ui::MenuRow>()) {
            const StringView label = ui::StaticElementCast<ui::MenuRow>(*child).LabelText();
            count += label.Find(word, StringComparison::CaseSensitive) != IndexNone ? 1u : 0u;
        }
    }

    return count;
}

bool TextIs(const Text& text, StringView expected) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == expected;
}

bool Same(LinearColor left, LinearColor right) noexcept {
    return left.r == right.r && left.g == right.g && left.b == right.b && left.a == right.a;
}

} // namespace

// 처리기가 정한 노드만 제목색이 바뀐다. 비우면 등록부의 색으로 돌아온다.
TEST(GraphView_PresenterTitleColor) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    REQUIRE(bench.Start(look));
    const auto title = [&](Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        CHECK(element != nullptr);
        return element != nullptr ? element->Content().titleColor : LinearColor{};
    };
    const LinearColor add = title(SampleAdd);
    const LinearColor other = title(SampleParamA);
    CHECK(!Same(add, PresentedTitle));

    bench.presenter->title = PresentedTitle;
    REQUIRE(bench.Refresh(true));
    CHECK(Same(title(SampleAdd), PresentedTitle));
    CHECK(Same(title(SampleParamA), other));

    bench.presenter->title.Reset();
    REQUIRE(bench.Refresh(true));
    CHECK(Same(title(SampleAdd), add));
}

// 처리기가 고친 제목은 그 종류의 노드에만 보이고, 설명 줄이 생기면 핀이 내려간다. 다시 채우라고
// 할 때까지는 앞의 제목이 남는다.
TEST(GraphView_PresenterAdjustsTitle) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    REQUIRE(bench.Start(look));
    const auto element = [&](Guid node) noexcept { return bench.canvas->FindNodeElement(node); };
    REQUIRE(element(SampleAdd) != nullptr && element(SampleParamA) != nullptr);
    const float titleHeight = element(SampleAdd)->Layout().title.Size().y;
    CHECK(element(SampleAdd)->Content().titleDetails.IsEmpty());

    bench.presenter->titleName = "MF_Blend";
    bench.presenter->titleDetails = "Library";
    REQUIRE(bench.Refresh(false));
    CHECK(!TextIs(element(SampleAdd)->Content().title, "MF_Blend"));

    REQUIRE(bench.Refresh(true));
    CHECK(TextIs(element(SampleAdd)->Content().title, "MF_Blend"));
    CHECK(TextIs(element(SampleAdd)->Content().titleDetails, "Library"));
    CHECK(element(SampleAdd)->Layout().title.Size().y > titleHeight);
    CHECK(!TextIs(element(SampleParamA)->Content().title, "MF_Blend"));

    bench.presenter->titleName = {};
    REQUIRE(bench.Refresh(true));
    CHECK(element(SampleAdd)->Content().titleDetails.IsEmpty());
    CHECK(element(SampleAdd)->Layout().title.Size().y == titleHeight);
}

// 숨은 핀은 연결이 있어도 줄이 없고 선도 경고도 없다. 연결은 문서에 남아, 다시 보이면 그대로
// 돌아온다(UE SGraphNodeMaterialResult::CreatePinWidgets).
TEST(GraphView_PresenterHidesConnectedPin) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    look.hidden = true;
    const usize edges = bench.sample.Main().edges.Size();
    REQUIRE(bench.Start(look));
    TestEnv& env = bench.env;
    CHECK(bench.Input(SampleAdd, env.pinA) == nullptr);
    CHECK(bench.Input(SampleAdd, env.pinB) != nullptr);
    CHECK(!bench.canvas->PinEndpoint({SampleAdd, env.pinA, PinDirection::Input}));
    // 연결 없는 핀도 숨는다(SampleDefaults의 A). 연결 없는 핀은 숨은 핀 목록에 없다.
    CHECK(bench.Input(SampleDefaults, env.pinA) == nullptr);
    const GraphNodeElement* defaults = bench.canvas->FindNodeElement(SampleDefaults);
    REQUIRE(defaults != nullptr);
    CHECK(defaults->Content().hiddenInputs.IsEmpty());
    const GraphNodeElement* add = bench.canvas->FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    REQUIRE(add->Content().hiddenInputs.Size() == 1);
    CHECK(add->Content().hiddenInputs[0].key == env.pinA);
    CHECK(!add->Content().hiddenInputs[0].name.IsEmpty());
    CHECK(!bench.canvas->PaintedWireLook(bench.AddEdge()));
    CHECK(bench.canvas->WireCount() == edges);
    (void)logs.logs.Pump();
    CHECK(logs.capture.count == 0);

    bench.presenter->hidden = false;
    REQUIRE(bench.Refresh(true));
    CHECK(bench.Input(SampleAdd, env.pinA) != nullptr);
    CHECK(bench.canvas->PaintedWireLook(bench.AddEdge()));
    CHECK(bench.canvas->WireCount() == edges);
}

// 쓰이지 않는 핀은 흐리고 값 편집기가 없으며, 닿은 선은 두께가 그대로인 흐린 색이다.
TEST(GraphView_PresenterDimsInactivePin) {
    PresenterBench bench;
    // 흐려지기 전의 핀에 값 편집기가 있어야 사라진 것을 본다.
    bench.env.schema.pinValues = true;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    REQUIRE(bench.Start(look));
    TestEnv& env = bench.env;
    const Optional<GraphWireLook> before = bench.canvas->PaintedWireLook(bench.AddEdge());
    REQUIRE(before);
    const GraphNodePinContent* pin = bench.Input(SampleDefaults, env.pinA);
    REQUIRE(pin != nullptr);
    CHECK(!pin->inactive);
    const auto kind = pin->value.info.kind;

    bench.presenter->inactive = true;
    REQUIRE(bench.Refresh(true));
    const Optional<GraphWireLook> after = bench.canvas->PaintedWireLook(bench.AddEdge());
    REQUIRE(after);
    CHECK(Same(after->color, editor::GraphInactiveWireColor));
    CHECK(after->thickness == before->thickness);
    pin = bench.Input(SampleDefaults, env.pinA);
    REQUIRE(pin != nullptr);
    CHECK(pin->inactive && pin->value.info.kind == GraphPinValueKind::None);
    CHECK(kind != GraphPinValueKind::None);

    // 그림과 이름이 흐린 색이다. 그림은 흐린 핀 하나뿐이고 옆 핀은 제 색이다.
    const GraphNodeElement* element = bench.canvas->FindNodeElement(SampleDefaults);
    REQUIRE(element != nullptr);
    const LinearColor dim = bench.canvas->NodeStyle().inactivePinColor;
    ui::PaintList list(env.allocator);
    editor::test::GraphViewTestIconProbe probe;
    list.SetVectorImageResolver(&probe);
    REQUIRE(element->OnPaint(list, 0));
    usize dimmed = 0;
    for (const ui::PaintBox& box : list.Boxes()) {
        const bool icon = box.resource == editor::test::GraphViewTestIconProbe::ResourceOf(
                                              editor::graph_icons::PinData) ||
                          box.resource == editor::test::GraphViewTestIconProbe::ResourceOf(
                                              editor::graph_icons::PinDataConnected);
        dimmed += icon && Same(box.color, dim) ? 1u : 0u;
    }

    CHECK(dimmed == 1);
    usize names = 0;
    for (usize index = 0; index < element->ChildCount(); ++index) {
        const ui::Element* child = element->ChildAt(index);
        if (child != nullptr && child->IsA<ui::TextLabel>()) {
            names +=
                Same(ui::StaticElementCast<ui::TextLabel>(*child).GetColor().value, dim) ? 1u : 0u;
        }
    }

    CHECK(names == 1);
}

// 숨은 핀에 이은 연결도 상대 핀의 메뉴에 핀 이름으로 보이고, 그리지 않는 선은 펴는 항목이 없다.
TEST(GraphView_PresenterHiddenPinInLinkMenu) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    look.hidden = true;
    look.name = RenamedPin;
    REQUIRE(bench.Start(look));
    const GraphPinRef value{SampleParamA, bench.env.pinValue, PinDirection::Output};
    REQUIRE(bench.canvas->OpenPinContextMenu(value, {0, 0}));
    REQUIRE(bench.Paint());
    const auto open = [&bench](StringView label) noexcept -> ui::MenuPanel* {
        ui::MenuPanel* panel = bench.canvas->OpenedContextMenu();
        for (usize index = 0; panel != nullptr && index < panel->ChildCount(); ++index) {
            ui::Element* child = panel->ChildAt(index);
            if (child == nullptr || !child->IsA<ui::MenuRow>()) {
                continue;
            }

            ui::MenuRow& row = ui::StaticElementCast<ui::MenuRow>(*child);
            if (row.LabelText() == label && row.OpenSubMenuFocused(0) && bench.Paint()) {
                ui::Element* content = row.MenuContent();
                return content != nullptr && content->IsA<ui::MenuPanel>()
                           ? &ui::StaticElementCast<ui::MenuPanel>(*content)
                           : nullptr;
            }
        }

        return nullptr;
    };
    const ui::MenuPanel* jump = open("Jump to Connection...");
    REQUIRE(jump != nullptr);
    CHECK(RowsWith(*jump, RenamedPin) == 1);
    const ui::MenuPanel* straighten = open("Straighten Connection...");
    REQUIRE(straighten != nullptr);
    CHECK(RowsWith(*straighten, RenamedPin) == 0);
    CHECK(RowsWith(*straighten, "Straighten Connection to") == 1);
}

// 끄는 동안 시작 핀이 숨으면 끌기가 끝나고 연결이 생기지 않는다.
TEST(GraphView_PresenterHidesDraggedPin) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    PresenterBench bench;
    REQUIRE(bench.Start(OnePinPresenter(bench.env.typeAdd, bench.env.pinB)));
    REQUIRE(bench.canvas->JumpToNode(SampleAdd));
    REQUIRE(bench.Paint());
    const Optional<Vec2> from =
        bench.canvas->PinEndpoint({SampleAdd, bench.env.pinB, PinDirection::Input});
    REQUIRE(from);
    REQUIRE(bench.Pointer(PointerEventType::Down, *from, input::MouseButton::Left));
    REQUIRE(bench.Pointer(PointerEventType::Move, *from - Vec2{60, 90}, input::MouseButton::Left));
    REQUIRE(bench.Paint());
    REQUIRE(bench.canvas->ConnectDragOpen());
    bench.presenter->hidden = true;
    REQUIRE(bench.Refresh(true));
    CHECK(!bench.canvas->ConnectDragOpen());
    REQUIRE(bench.Pointer(PointerEventType::Up, *from - Vec2{60, 90}, input::MouseButton::Left));
    CHECK(!bench.canvas->ActionMenuOpen());
}

// 쓰이지 않는 핀에서 끄는 미리보기 선도 흐리다(연결은 막지 않는다).
TEST(GraphView_PresenterDimsPreviewWire) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinB);
    look.inactive = true;
    REQUIRE(bench.Start(look));
    REQUIRE(bench.canvas->JumpToNode(SampleAdd));
    REQUIRE(bench.Paint());
    const Optional<Vec2> from =
        bench.canvas->PinEndpoint({SampleAdd, bench.env.pinB, PinDirection::Input});
    REQUIRE(from);
    REQUIRE(bench.Pointer(PointerEventType::Down, *from, input::MouseButton::Left));
    REQUIRE(bench.Pointer(PointerEventType::Move, *from - Vec2{60, 90}, input::MouseButton::Left));
    REQUIRE(bench.Paint());
    REQUIRE(bench.canvas->ConnectDragOpen());
    const Optional<GraphPreviewWire> wire = bench.canvas->PreviewWireAt(0);
    REQUIRE(wire);
    CHECK(Same(wire->look.color, editor::GraphInactiveWireColor));
    CHECK(bench.canvas->CancelInteraction());
}

// 처리기가 준 이름과 툴팁이 서술 이름 대신 보인다. 툴팁 창구의 글이 있으면 그것이 앞선다.
TEST(GraphView_PresenterNamesPin) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    look.name = RenamedPin;
    look.toolTip = PinHint;
    REQUIRE(bench.Start(look));
    TestEnv& env = bench.env;
    const GraphNodePinContent* pin = bench.Input(SampleAdd, env.pinA);
    REQUIRE(pin != nullptr);
    CHECK(TextIs(pin->name, RenamedPin) && TextIs(pin->toolTip, PinHint));
    const GraphNodePinContent* other = bench.Input(SampleAdd, env.pinB);
    REQUIRE(other != nullptr);
    CHECK(!TextIs(other->name, RenamedPin) && other->toolTip.IsEmpty());

    REQUIRE(bench.canvas->JumpToNode(SampleAdd));
    REQUIRE(bench.Paint());
    const Optional<Vec2> at = bench.canvas->PinEndpoint({SampleAdd, env.pinA, PinDirection::Input});
    REQUIRE(at);
    REQUIRE(bench.Pointer(PointerEventType::Move, *at, input::MouseButton::Left));
    REQUIRE(bench.canvas->HoveredPin());
    CHECK(bench.canvas->HasToolTip());
    REQUIRE(bench.canvas->MakeToolTip());
    CHECK(bench.shaper->LastText() == PinHint);
    // 머문 채 글이 바뀌면 다음에 뜨는 툴팁은 새 글이고, 글이 없어지면 툴팁도 없다.
    bench.presenter->toolTip = RenamedPin;
    REQUIRE(bench.Refresh(true));
    REQUIRE(bench.canvas->MakeToolTip());
    CHECK(bench.shaper->LastText() == RenamedPin);
    bench.presenter->toolTip = {};
    REQUIRE(bench.Refresh(true));
    CHECK(!bench.canvas->HasToolTip());
    bench.presenter->toolTip = PinHint;
    REQUIRE(bench.Refresh(true));
    CHECK(bench.canvas->HasToolTip());
    bench.canvas->SetPinToolTipSource(GraphCanvas::PinToolTipSource::CreateLambda(
        [](const GraphPinRef&) noexcept { return Text::FromValue("Source"); }));
    REQUIRE(bench.canvas->MakeToolTip());
    CHECK(bench.shaper->LastText() == "Source");
}

// 이름을 쓰지 않는 핀은 서술 이름도 키도 보이지 않고, 상대 핀의 메뉴에는 노드 제목만 나온다(UE
// 이름 없는 출력 — SpaceText).
TEST(GraphView_PresenterUnnamedPin) {
    PresenterBench bench;
    OnePinPresenter look(bench.env.typeAdd, bench.env.pinA);
    look.name = RenamedPin;
    look.unnamed = true;
    REQUIRE(bench.Start(look));
    const GraphNodePinContent* pin = bench.Input(SampleAdd, bench.env.pinA);
    REQUIRE(pin != nullptr);
    CHECK(pin->name.IsEmpty());
    const GraphNodePinContent* other = bench.Input(SampleAdd, bench.env.pinB);
    REQUIRE(other != nullptr);
    CHECK(!other->name.IsEmpty());
    // 이름이 돌아오면 글도 돌아온다.
    bench.presenter->unnamed = false;
    REQUIRE(bench.Refresh(true));
    pin = bench.Input(SampleAdd, bench.env.pinA);
    REQUIRE(pin != nullptr);
    CHECK(TextIs(pin->name, RenamedPin));
}

// Update가 거짓이면 어느 노드도 다시 채우지 않고, 참이면 모두 한 번 다시 채운다(요소는 그대로).
TEST(GraphView_PresenterRefillsOnlyOnChange) {
    PresenterBench bench;
    REQUIRE(bench.Start(OnePinPresenter(bench.env.typeAdd, bench.env.pinA)));
    const GraphNodeElement* add = bench.canvas->FindNodeElement(SampleAdd);
    const GraphNodeElement* param = bench.canvas->FindNodeElement(SampleParamA);
    REQUIRE(add != nullptr && param != nullptr);
    const uint64 addFills = add->FillRevision();
    const uint64 paramFills = param->FillRevision();
    const uint64 rebuilds = bench.canvas->NodeRebuildCount();
    const uint32 updates = bench.presenter->updates;
    REQUIRE(bench.Refresh(false));
    CHECK(bench.presenter->updates == updates + 1);
    CHECK(add->FillRevision() == addFills && param->FillRevision() == paramFills);
    // 알림이 없으면 묻지도 않는다.
    REQUIRE(bench.Paint());
    CHECK(bench.presenter->updates == updates + 1);

    REQUIRE(bench.Refresh(true));
    CHECK(add->FillRevision() == addFills + 1 && param->FillRevision() == paramFills + 1);
    CHECK(bench.canvas->NodeRebuildCount() == rebuilds);
    CHECK(bench.canvas->FindNodeElement(SampleAdd) == add);

    // 처리기를 떼면 보통 모양으로 다시 만든다.
    bench.presenter->hidden = true;
    REQUIRE(bench.Refresh(true));
    CHECK(bench.Input(SampleAdd, bench.env.pinA) == nullptr);
    bench.canvas->SetPinPresenter({});
    REQUIRE(bench.Paint());
    CHECK(bench.Input(SampleAdd, bench.env.pinA) != nullptr);
}

} // namespace graph_pin_presenter_tests_file
