#include "GraphGalleryPage.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/TextComboBox.h>

namespace rocks::editor {

namespace {

// self-test 캡처 파일이다(Saved/RocksStrata — 곡선·꺾은선).
constexpr StringView GalleryCaptureFileName = "GalleryNodeGraph.ppm";
constexpr StringView GalleryLineCaptureFileName = "GalleryNodeGraphLine.ppm";
constexpr StringView GalleryMenuCaptureFileName = "GalleryNodeGraphMenu.ppm";
constexpr StringView GalleryPinMenuCaptureFileName = "GalleryNodeGraphPinMenu.ppm";
constexpr StringView GalleryArrangedCaptureFileName = "GalleryNodeGraphArranged.ppm";
constexpr StringView GalleryAdvancedCaptureFileName = "GalleryNodeGraphAdvanced.ppm";
// 화살표 줄 확인 뒤 포인터를 둘 패널 점이다(노드 밖 왼쪽 위).
constexpr Vec2 GalleryPointerParkPanelPoint{2.0f, 2.0f};
// 노드 생성 메뉴 캡처의 검색어와 그때 보일 항목 수다(Clamp·Constant Clamp — 11.4.7절 NG5e1).
constexpr StringView GalleryMenuSearch = "cl";
constexpr usize GalleryMenuSearchShown = 2;
// 메뉴를 여는 캔버스 패널 점이다(왼쪽 위 — 400×400 메뉴가 창 안에 들어간다).
constexpr Vec2 GalleryMenuPanelPoint{48.0f, 48.0f};
// 위 줄 여백(패널 px)이다.
constexpr float GalleryToolbarPadding = 6.0f;
// 연결선 모양 고르기 선택지다(GraphWireShape 순서 — 칸 번호가 enum 값이다).
constexpr StringView GalleryWireShapeOptions[] = {"Curve", "Line"};
static_assert(sizeof(GalleryWireShapeOptions) / sizeof(GalleryWireShapeOptions[0]) ==
                  static_cast<usize>(GraphWireShape::Line) + 1,
              "every GraphWireShape needs a gallery option");

// 자가 검사의 메모리 클립보드다(OS 클립보드를 건드리지 않는다 — 11.4.8절 NG5f1). 클립보드
// 함수가 함수 포인터라 파일 정적 버퍼를 쓴다(소유 스레드 전용, 검사가 끝나면 비운다).
constexpr usize GalleryClipboardCapacity = 64 * 1024;
char GalleryClipboardBytes[GalleryClipboardCapacity];
usize GalleryClipboardSize = 0;

Result<void> GalleryClipboardRead(String& output) noexcept {
    output.Clear();
    return output.TryAppend(StringView(GalleryClipboardBytes, GalleryClipboardSize));
}

Result<void> GalleryClipboardWrite(StringView text) noexcept {
    if (text.ByteCount() > GalleryClipboardCapacity) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < text.ByteCount(); ++index) {
        GalleryClipboardBytes[index] = text.Data()[index];
    }

    GalleryClipboardSize = text.ByteCount();
    return Result<void>::Success();
}

GraphWireShape GalleryWireShapeAt(int32 index) noexcept {
    return index == static_cast<int32>(GraphWireShape::Line) ? GraphWireShape::Line
                                                             : GraphWireShape::Curve;
}

} // namespace

GraphGalleryPage::GraphGalleryPage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                   ModuleLease lease) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      sample_(allocator, Move(lease)) {
}

GraphGalleryPage::~GraphGalleryPage() noexcept {
    // 캔버스는 자식이라 표본보다 늦게 부서진다 — 표본의 문서·등록표를 참조하는 모델과 표본이 쥔
    // 클립보드 text 문맥을 먼저 놓는다(Info 한 줄이 남는다 — 문맥 없음 통지).
    if (canvas_.Get() != nullptr) {
        (void)canvas_->SetModel(SharedPtr<GraphViewModel>());
        canvas_->SetClipboard({});
    }
}

Result<void> GraphGalleryPage::Initialize(const EditorCommands* commands) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (shaper_.Get() == nullptr) {
        Log::Error(LogGraphView, "The node graph gallery page needs the shell text shaper");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ready = sample_.Initialize(); !ready) {
        Log::Error(LogGraphView, "The node graph gallery sample could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, shaper_);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    canvas_ = canvas.Value();
    canvas_->SetVisuals(sample_.Visuals());
    // SetModel이 진단 표지를 비우므로 모델을 먼저 붙인다.
    if (auto modeled = canvas_->SetModel(sample_.Model()); !modeled) {
        return modeled;
    }

    if (auto diagnosed = canvas_->SetDiagnostics(sample_.Diagnostics()); !diagnosed) {
        return diagnosed;
    }

    // 선택 그림(위에 그림·주황 테두리)의 표본으로 노드 하나를 골라 둔다(NG5c).
    const Guid selected[] = {sample_.SelectedNode()};
    canvas_->SetSelection(selected);

    // 편집 명령과 복사·붙여넣기다(11.4.8절 NG5f1 — 패널 범위 명령 목록, OS 클립보드).
    canvas_->SetClipboard({.text = sample_.TextContext(), .sourceAsset = sample_.Asset()});
    // GraphEditor 셋이 없으면 캔버스가 Info를 남긴다(GD-V72 — 갤러리는 따로 남기지 않는다).
    const ui::CommandSet* generic =
        commands != nullptr ? commands->FindSet(GenericCommandSetName) : nullptr;
    const ui::CommandSet* graphEditor =
        commands != nullptr ? commands->FindSet(GraphEditorCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogGraphView, "The node graph gallery page has no Generic command set; edit "
                                   "keys are unavailable");
    } else if (auto bound = canvas_->SetCommands(generic, graphEditor, &commands->Bindings());
               !bound) {
        return bound;
    }

    if (auto added = TryAddChild(canvas_); !added) {
        return added;
    }

    // 연결선 모양 고르기(GD-V37 — 기본 Curve).
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    wireShape_ = combo.Value();
    ui::TextComboBox::Args args;
    args.options = Span<const StringView>(GalleryWireShapeOptions);
    args.selected = static_cast<int32>(GraphWireShape::Curve);
    args.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
        [this](int32 index, StringView, ui::SelectionCause) noexcept {
            if (index >= 0 && canvas_.Get() != nullptr) {
                canvas_->SetWireShape(GalleryWireShapeAt(index));
            }
        });
    args.labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
        return index == static_cast<usize>(GraphWireShape::Line)
                   ? Text(Loc("GraphView.Gallery.LineWires", "Line wires"))
                   : Text(Loc("GraphView.Gallery.CurveWires", "Curve wires"));
    });
    if (auto initialized = wireShape_->Initialize(Move(args)); !initialized) {
        return initialized;
    }

    if (auto added = TryAddChild(wireShape_); !added) {
        return added;
    }

    initialized_ = true;
    return Result<void>::Success();
}

bool GraphGalleryPage::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogGraphView, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    if (!expect(initialized_ && canvas_.Get() != nullptr,
                "the node graph gallery page has a canvas")) {
        return false;
    }

    // 노드·연결선 표는 배치에서 맞춘다. 갤러리는 쪽을 보인 직후(창 배치 전) 부르므로 캡처가 있으면
    // 캡처(창 그리기)가 실제 크기로 배치한다 — 첫 배치가 처음 전체 보기를 정하므로 다른 크기로 먼저
    // 놓지 않는다. 캡처가 없고 아직 배치 전이면(창 없는 시험) 기본 크기로 한 번 놓는다.
    const ui::Geometry& geometry = GetGeometry();
    const bool sized = geometry.size.x > 0.0f && geometry.size.y > 0.0f;
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(GalleryCaptureFileName),
               "the node graph gallery page is captured");
        // 꺾은선도 고르기로 바꿔 남기고 되돌린다(GD-V36 — 두 모양 모두 눈으로 확인).
        const bool switched =
            wireShape_.Get() != nullptr &&
            static_cast<bool>(wireShape_->Select(static_cast<int32>(GraphWireShape::Line)));
        expect(switched && canvas_->WireShape() == GraphWireShape::Line,
               "the node graph gallery switches to line wires");
        expect(context.capture.Execute(GalleryLineCaptureFileName),
               "the node graph gallery page is captured with line wires");
        if (wireShape_.Get() != nullptr) {
            (void)wireShape_->Select(static_cast<int32>(GraphWireShape::Curve));
        }

        expect(canvas_->WireShape() == GraphWireShape::Curve,
               "the node graph gallery switches back to curve wires");
        // 노드 생성 메뉴를 열어 검색한 채로 남기고 닫는다(GD-V49 — 메뉴 모양을 눈으로 확인).
        const Vec2 menuPoint = canvas_->View().PanelToGraph(GalleryMenuPanelPoint);
        const bool opened = static_cast<bool>(canvas_->OpenActionMenu(menuPoint, {}));
        GraphActionMenu* menu = canvas_->OpenedActionMenu();
        const bool searched =
            opened && menu != nullptr && static_cast<bool>(menu->SetSearch(GalleryMenuSearch));
        if (expect(searched && menu->ShownEntryCount() == GalleryMenuSearchShown &&
                       menu->SelectedEntry() &&
                       menu->EntryAt(*menu->SelectedEntry()).displayName == "Clamp",
                   "the node graph gallery menu finds Clamp first for 'cl'")) {
            expect(context.capture.Execute(GalleryMenuCaptureFileName),
                   "the node graph gallery page is captured with its node menu");
        }

        canvas_->CloseActionMenu();
        expect(!canvas_->ActionMenuOpen(), "the node graph gallery menu closes");
        // 핀 문맥 메뉴(연결 셋인 출력 핀)를 그 핀 끝에 열어 남기고 닫는다(GD-V58 — 항목 모양을
        // 눈으로 확인). 여는 일이 그 노드 하나로 선택을 바꾸므로 닫은 뒤 표본 선택으로 되돌린다.
        const GraphPinRef menuPin = sample_.MenuPin();
        // PinEndpoint는 패널 좌표다 — 메뉴는 그래프 좌표 점을 받는다.
        const Optional<Vec2> pinPoint = canvas_->PinEndpoint(menuPin);
        const bool pinOpened =
            pinPoint && static_cast<bool>(canvas_->OpenPinContextMenu(
                            menuPin, canvas_->View().PanelToGraph(*pinPoint), {}));
        if (expect(pinOpened && canvas_->OpenedContextMenu() != nullptr,
                   "the node graph gallery opens a pin context menu")) {
            expect(context.capture.Execute(GalleryPinMenuCaptureFileName),
                   "the node graph gallery page is captured with its pin context menu");
        }

        canvas_->CloseContextMenu();
        expect(!canvas_->ContextMenuOpen(), "the node graph gallery pin context menu closes");
        const Guid restored[] = {sample_.SelectedNode()};
        canvas_->SetSelection(restored);
        // 고급 핀 화살표 줄(11.4.11절 ME0c): 실제 포인터 사건으로 눌러 펼치고, 내려간 줄로
        // 포인터를 옮겨 hover 바탕과 함께 남기고, undo한 뒤 포인터를 노드 밖으로 옮긴다.
        expect(CheckAdvancedArrow(context), "the node graph gallery toggles advanced pins");
    } else if (sized) {
        expect(static_cast<bool>(Arrange(geometry)), "the node graph gallery page is arranged");
    } else {
        // 위 줄·캔버스 원하는 크기를 먼저 재고 쪽 전체 크기로 놓는다.
        const bool measured = static_cast<bool>(Prepass(1.0f));
        expect(measured && static_cast<bool>(Arrange(ui::Geometry::Root(GetDesiredSize(), {}))),
               "the node graph gallery page is arranged");
    }

    expect(canvas_->NodeElementCount() == sample_.NodeCount(),
           "the node graph gallery shows every sample node");
    expect(canvas_->WireCount() == sample_.EdgeCount(),
           "the node graph gallery shows every sample wire");
    expect(canvas_->CommentElementCount() == sample_.CommentCount(),
           "the node graph gallery shows every sample comment");
    const GraphNodeElement* selected = canvas_->FindNodeElement(sample_.SelectedNode());
    expect(canvas_->Selection().Count() == 1 && selected != nullptr && selected->Selected(),
           "the node graph gallery shows its selected sample node");

    // 복사·붙여넣기(11.4.8절 NG5f1): 메모리 클립보드로 선택 노드를 Duplicate하고 Undo로 되돌린다
    // (캡처 뒤 — 스냅샷은 바뀌지 않는다).
    const GraphCanvasClipboard shellClipboard = canvas_->Clipboard();
    GraphCanvasClipboard memoryClipboard = shellClipboard;
    memoryClipboard.platform = ui::Platform{.readClipboardText = &GalleryClipboardRead,
                                            .writeClipboardText = &GalleryClipboardWrite};
    canvas_->SetClipboard(memoryClipboard);
    const usize nodesBefore = ModelNodeCount();
    const usize undoBefore = sample_.Model()->UndoCount();
    const bool duplicated = canvas_->DuplicateSelection();
    expect(duplicated && ModelNodeCount() == nodesBefore + 1 && canvas_->Selection().Count() == 1 &&
               !canvas_->IsSelected(sample_.SelectedNode()) &&
               sample_.Model()->UndoCount() == undoBefore + 1,
           "the node graph gallery duplicates its selected node as one undo step");
    if (duplicated) {
        expect(canvas_->UndoEdit() && ModelNodeCount() == nodesBefore &&
                   sample_.Model()->UndoCount() == undoBefore,
               "the node graph gallery undoes the duplicate");
    }

    canvas_->SetClipboard(shellClipboard);
    GalleryClipboardSize = 0;

    // 자동 배치(11.4.9절 NG6a GD-V86): 선택 없이 그래프 전체를 편집 하나로 놓고 undo로 되돌린다.
    // 캡처가 있으면 전체 보기로 맞춰 남긴다(배치 결과를 눈으로 확인). 앞 Undo가 바꾼 노드 표를
    // 먼저 배치로 맞춘다(측정 전 노드는 자동 배치가 거부한다).
    canvas_->ClearSelection();
    const GraphViewTransform view = canvas_->View();
    expect(static_cast<bool>(Arrange(GetGeometry())),
           "the node graph gallery page is arranged before auto arrange");
    const usize undoArrange = sample_.Model()->UndoCount();
    const bool autoArranged =
        canvas_->AutoArrange().IsSuccess() && sample_.Model()->UndoCount() == undoArrange + 1;
    expect(autoArranged, "the node graph gallery auto arranges its graph as one undo step");
    if (autoArranged && context.capture.IsBound()) {
        expect(canvas_->FitAll() && context.capture.Execute(GalleryArrangedCaptureFileName),
               "the node graph gallery page is captured after auto arrange");
    }

    if (autoArranged) {
        expect(canvas_->UndoEdit() && sample_.Model()->UndoCount() == undoArrange,
               "the node graph gallery undoes the auto arrange");
    }

    canvas_->SetView(view);
    const Guid restored[] = {sample_.SelectedNode()};
    canvas_->SetSelection(restored);
    return passed;
}

bool GraphGalleryPage::CheckAdvancedArrow(const PanelSelfCheckContext& context) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    const GraphNodeElement* folded = nullptr;
    for (usize index = 0; index < canvas_->NodeElementCount(); ++index) {
        const GraphNodeElement* node = canvas_->NodeElementAt(index);
        if (node != nullptr && node->Layout().hasAdvancedArrow) {
            folded = node;
        }
    }

    if (app == nullptr || folded == nullptr || folded->Content().showAdvanced) {
        Log::Error(LogGraphView,
                   "The node graph gallery has no window or no folded advanced pin node to check");
        return false;
    }

    const Guid node = folded->Content().node;
    const ui::Geometry& geometry = canvas_->GetGeometry();
    const Vec2 arrow = geometry.render.Apply(canvas_->View().GraphToPanel(
        folded->GraphPosition() + folded->Layout().advancedArrow.Center()));
    const auto route = [app](ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app->RoutePointer(event));
    };
    // 모델 배치의 펼침이다(캔버스 Element는 다음 배치에서 다시 채운다).
    const auto modelShown = [this, node]() noexcept {
        auto read = sample_.Model()->Read();
        if (!read) {
            return false;
        }

        for (const nodegraph::GraphLayout& graph : read.Value().Layout().graphs) {
            for (const nodegraph::NodeLayout& layout : graph.nodes) {
                if (layout.node == node) {
                    return layout.showAdvanced;
                }
            }
        }

        return false;
    };
    const usize undoBefore = sample_.Model()->UndoCount();
    const bool clicked = route(ui::PointerEventType::Move, arrow) &&
                         route(ui::PointerEventType::Down, arrow) &&
                         route(ui::PointerEventType::Up, arrow);
    const bool shown = clicked && modelShown() && sample_.Model()->UndoCount() == undoBefore + 1;
    bool passed = shown;
    if (shown && context.capture.IsBound()) {
        // 펼치면 화살표 줄이 핀 줄만큼 내려간다 — 다시 배치해 새 줄을 잰 뒤 포인터를 그 줄로
        // 옮겨 hover 바탕과 함께 남긴다.
        const GraphNodeElement* expanded = nullptr;
        const ui::Geometry page = GetGeometry();
        if (Arrange(page)) {
            expanded = canvas_->FindNodeElement(node);
        }

        const bool hovered =
            expanded != nullptr && expanded->Content().showAdvanced &&
            route(ui::PointerEventType::Move,
                  geometry.render.Apply(canvas_->View().GraphToPanel(
                      expanded->GraphPosition() + expanded->Layout().advancedArrow.Center()))) &&
            expanded->AdvancedArrowState() == GraphAdvancedArrowState::Hovered;
        if (!hovered) {
            Log::Error(LogGraphView,
                       "The node graph gallery could not hover the moved advanced pin arrow");
        }

        passed = context.capture.Execute(GalleryAdvancedCaptureFileName) && hovered;
    }

    if (shown) {
        passed = canvas_->UndoEdit() && sample_.Model()->UndoCount() == undoBefore && passed;
    }

    const Vec2 park = geometry.render.Apply(GalleryPointerParkPanelPoint);
    return route(ui::PointerEventType::Move, park) && passed;
}

usize GraphGalleryPage::ModelNodeCount() const noexcept {
    auto read = sample_.Model()->Read();
    if (!read) {
        return 0;
    }

    usize count = 0;
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        count += graph.nodes.Size();
    }

    return count;
}

Vec2 GraphGalleryPage::ComputeDesiredSize(float) const noexcept {
    const Vec2 canvas = canvas_.Get() != nullptr ? canvas_->GetDesiredSize() : Vec2{};
    const float toolbar = ToolbarHeight();
    const float combo = wireShape_.Get() != nullptr
                            ? wireShape_->GetDesiredSize().x + GalleryToolbarPadding * 2.0f
                            : 0.0f;
    return {math::Max(canvas.x, combo), canvas.y + toolbar};
}

float GraphGalleryPage::ToolbarHeight() const noexcept {
    return wireShape_.Get() != nullptr
               ? wireShape_->GetDesiredSize().y + GalleryToolbarPadding * 2.0f
               : 0.0f;
}

Result<void> GraphGalleryPage::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 위 줄: 연결선 모양 고르기(왼쪽 위, 원하는 크기).
    const float toolbar = math::Min(ToolbarHeight(), geometry.size.y);
    if (wireShape_.Get() != nullptr) {
        const Vec2 size = wireShape_->GetDesiredSize();
        if (auto placed = wireShape_->Arrange(geometry.MakeChild(
                size,
                ui::AffineTransform2D{1, 0, 0, 1, GalleryToolbarPadding, GalleryToolbarPadding}, {},
                {}));
            !placed) {
            return placed;
        }
    }

    if (canvas_.Get() == nullptr) {
        return Result<void>::Success();
    }

    // 나머지는 캔버스다.
    const Vec2 canvasSize{geometry.size.x, math::Max(geometry.size.y - toolbar, 0.0f)};
    return canvas_->Arrange(
        geometry.MakeChild(canvasSize, ui::AffineTransform2D{1, 0, 0, 1, 0, toolbar}, {}, {}));
}

} // namespace rocks::editor
