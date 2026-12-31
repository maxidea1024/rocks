#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionStandIn.h"
#include "NodePreviews/MaterialNodePicture.h"
#include "NodePreviews/MaterialNodePreviews.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 머티리얼 편집기 창의 노드 그림이다(Docs/Design/MaterialEditor 12.5b절).
namespace rocks::editor {

namespace {

constexpr TextLiteral NodePreviewEnableText =
    Loc("MaterialEditor.NodeMenu.EnableRealtimePreview", "Enable Realtime Preview");
constexpr TextLiteral NodePreviewEnableToolTip =
    Loc("MaterialEditor.NodeMenu.EnableRealtimePreviewToolTip",
        "Enables realtime previewing of this expression node");
constexpr TextLiteral NodePreviewDisableText =
    Loc("MaterialEditor.NodeMenu.DisableRealtimePreview", "Disable Realtime Preview");
constexpr TextLiteral NodePreviewDisableToolTip =
    Loc("MaterialEditor.NodeMenu.DisableRealtimePreviewToolTip",
        "Disables realtime previewing of this expression node");

// self-check가 더하는 노드다: 값이 있는 노드, 입력이 빠져 그릴 수 없는 노드, 시간에 따라 달라지는
// 노드, 자리마다 값이 다른 노드.
constexpr StringView NodePreviewCheckColor = "Constant3";
constexpr StringView NodePreviewCheckBroken = "Normalize";
constexpr StringView NodePreviewCheckTime = "Time";
constexpr StringView NodePreviewCheckCoordinate = "Texture Coordinate";
// 있던 노드와 겹치지 않게 그 아래에 둔다.
constexpr Vec2 NodePreviewCheckColorPlace{-260, 120};
constexpr Vec2 NodePreviewCheckBrokenPlace{-60, 120};
constexpr Vec2 NodePreviewCheckTimePlace{140, 120};
constexpr Vec2 NodePreviewCheckCoordinatePlace{-460, 120};
constexpr usize NodePreviewCheckEdits = 4;
constexpr StringView NodePreviewCapture = "MaterialNodePreviews.ppm";
// 셰이더 컴파일을 기다리는 한도다(초). 캐시가 빈 첫 실행은 오래 걸린다.
constexpr double NodePreviewCheckSeconds = 300.0;
// 값 툴팁을 볼 칸과 그 칸 가운데의 텍스처 좌표다: (4.5 / 16, 10.5 / 16).
constexpr Vec2 NodeValueCheckCell{4, 10};
constexpr StringView NodeValueCheckText = "0.28, 0.66";
constexpr StringView NodeValueCapture = "MaterialNodeValue.ppm";
// 툴팁이 뜨고 값이 오기를 기다리는 한도다(초).
constexpr double NodeValueCheckSeconds = 30.0;

} // namespace

void MaterialEditorWindow::AddRealtimePreviewEntry(const WeakPtr<GraphCanvas>& weak,
                                                   const GraphContextMenuContext& context,
                                                   ui::MenuBuilder& menu) noexcept {
    const SharedPtr<GraphCanvas> canvas = weak.Lock();
    const GraphNodeElement* element = canvas ? canvas->FindNodeElement(context.node) : nullptr;
    if (element == nullptr || !element->Content().bodyArrow) {
        return;
    }

    const bool isLive = element->Content().bodyLive;
    const Guid node = context.node;
    // 여러 노드를 골랐으면 하지 않는다(UE OnToggleRealtimePreview).
    const bool isSingle = context.selection.Size() == 1;
    ui::MenuAction action{
        .execute = Delegate<void()>::CreateLambda([weak, node, isLive]() noexcept {
            if (const SharedPtr<GraphCanvas> target = weak.Lock()) {
                (void)target->SetNodeBodyLive(node, !isLive);
            }
        }),
        .canExecute = Delegate<bool()>::CreateLambda([weak, isSingle]() noexcept {
            const SharedPtr<GraphCanvas> target = weak.Lock();
            return isSingle && target && target->Model() && !target->Model()->IsReadOnly();
        }),
        .toolTip = Text(isLive ? NodePreviewDisableToolTip : NodePreviewEnableToolTip)};
    menu.AddEntry(Text(isLive ? NodePreviewDisableText : NodePreviewEnableText), Move(action));
}

Result<void>
MaterialEditorWindow::BuildNodePreviews(const MaterialEditorWindowArgs& args) noexcept {
    const AssetEditorPreviewArgs& preview = args.editor->preview;
    if (preview.renderer == nullptr || preview.textures == nullptr || args.catalog == nullptr ||
        !args.nodeTarget || args.previewBundles == nullptr || args.nodeFormatId.IsEmpty()) {
        Log::Info(LogEditorMaterial,
                  "The nodes of the material {Asset} show no previews: this run cannot compile or "
                  "draw them",
                  asset_);
        return Result<void>::Success();
    }

    auto textures = MakeShellNodeTextureAccess(allocator_, *preview.textures);
    if (!textures) {
        return Result<void>::Failure(textures.Error());
    }

    auto made = SharedPtr<MaterialNodePreviews>::TryMake(
        allocator_, allocator_,
        MaterialNodePreviews::Args{
            .packages = assets_->Packages(),
            .catalog = *args.catalog,
            .readRevision = Delegate<uint64()>::CreateLambda(
                [document = document_]() noexcept { return document->Revision(); }),
            .material = material_,
            .isInView = Delegate<bool(Guid)>::CreateLambda(
                [weak = WeakPtr<GraphCanvas>(canvas_)](Guid node) noexcept {
                    const SharedPtr<GraphCanvas> canvas = weak.Lock();
                    return canvas && canvas->IsNodeInView(node);
                }),
            .target = *args.nodeTarget,
            .formatId = args.nodeFormatId,
            .renderer = *preview.renderer,
            .shaper = args.editor->details.shaper,
            .bundles = *args.previewBundles,
            .textures = Move(textures.Value()),
            .preferences = *args.preferences,
            .applied = args.editor->appliedEdits,
            .edited = asset_,
            .standIn = standIn_.Get()});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(); !ready) {
        return ready;
    }

    nodePreviews_ = Move(made.Value());
    canvas_->SetNodeBodySource(SharedPtr<GraphNodeBodySource>(nodePreviews_));
    return Result<void>::Success();
}

void MaterialEditorWindow::ReleaseNodePreviews() noexcept {
    if (!nodePreviews_) {
        return;
    }

    canvas_->SetNodeBodySource({});
    // 명령이 약하게 잡으므로 객체는 남긴다.
    nodePreviews_->Stop();
}

bool MaterialEditorWindow::SelfCheckNodeValue(const PanelSelfCheckContext& context,
                                              Guid node) noexcept {
    const SharedPtr<MaterialNodePicture> picture = nodePreviews_->FindPicture(node);
    ui::Application* const app = ui::Application::Find(*canvas_);
    // 앞 검사가 보기를 옮겼어도 노드가 화면에 있게 한다.
    if (!picture || app == nullptr || !canvas_->JumpToNode(node) || !context.drawFrames.Execute()) {
        return false;
    }

    const Vec2 cell = Vec2{MaterialNodePictureSize, MaterialNodePictureSize} /
                      static_cast<float>(MaterialNodeValueSide);
    const Vec2 local = Vec2{MaterialNodePicturePadding, MaterialNodePicturePadding} +
                       (NodeValueCheckCell + Vec2{0.5f, 0.5f}) * cell;
    const Vec2 point = picture->GetGeometry().render.Apply(local);
    if (!app->RoutePointer({.type = ui::PointerEventType::Move, .position = point})) {
        return false;
    }

    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    bool drawn = true;
    while (drawn && (picture->ValueText().IsEmpty() || !app->IsToolTipOpen(0)) &&
           static_cast<double>(platform::MonotonicTicks() - start) / frequency <
               NodeValueCheckSeconds) {
        drawn = context.drawFrames.Execute();
        Update();
    }

    // 마지막 Update가 넣은 글을 그린다.
    drawn = drawn && context.drawFrames.Execute();
    const bool isRight = picture->ValueText() == NodeValueCheckText && app->IsToolTipOpen(0);
    if (!isRight) {
        Log::Error(LogEditorMaterial,
                   "The value tooltip shows \"{Text}\" instead of \"{Expected}\"",
                   picture->ValueText(), NodeValueCheckText);
    }

    const bool captured = !context.capture.IsBound() || context.capture.Execute(NodeValueCapture);
    // 캔버스 귀퉁이로 옮기면 툴팁이 닫히고 읽기를 거둔다.
    const Vec2 away = canvas_->GetGeometry().render.Apply({1, 1});
    const bool left =
        app->RoutePointer({.type = ui::PointerEventType::Move, .position = away}).IsOk();
    Update();
    return drawn && isRight && captured && left && picture->ValueText().IsEmpty();
}

bool MaterialEditorWindow::SelfCheckNodePreviews(const PanelSelfCheckContext& context) noexcept {
    if (!nodePreviews_ || !context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node preview self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto settle = [&]() noexcept {
        const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
        const uint64 start = platform::MonotonicTicks();
        // 새 노드는 한 번 그린 뒤에 그림을 만든다.
        bool drawn = context.drawFrames.Execute();
        Update();
        while (drawn && !nodePreviews_->IsSettled()) {
            const double elapsed =
                static_cast<double>(platform::MonotonicTicks() - start) / frequency;
            if (elapsed > NodePreviewCheckSeconds) {
                return false;
            }

            drawn = context.drawFrames.Execute();
            Update();
            nodePreviews_->PublishShaders();
        }

        // 마지막 Update가 넣은 그림을 그린다.
        return drawn && context.drawFrames.Execute();
    };
    const auto add = [&](StringView name, Vec2 place) noexcept {
        canvas_->ClearSelection();
        return AddNodeFromMenu({}, name, place) && canvas_->Selection().Count() == 1
                   ? *canvas_->Selection().begin()
                   : Guid{};
    };

    const Guid color = add(NodePreviewCheckColor, NodePreviewCheckColorPlace);
    const Guid broken = add(NodePreviewCheckBroken, NodePreviewCheckBrokenPlace);
    const Guid time = add(NodePreviewCheckTime, NodePreviewCheckTimePlace);
    const Guid coordinate = add(NodePreviewCheckCoordinate, NodePreviewCheckCoordinatePlace);
    // 그림은 화면에 보이는 노드만 만든다. 좁은 창에서도 모두 보이게 한다.
    (void)canvas_->FitAll();
    canvas_->ClearSelection();
    // 더한 노드의 요소는 다음 프레임이 만든다.
    const bool drawn = context.drawFrames.Execute();
    usize edits = 0;
    if (expect(drawn && !(color == Guid{}) && !(broken == Guid{}) && !(time == Guid{}) &&
                   !(coordinate == Guid{}),
               "four nodes can be added")) {
        edits = NodePreviewCheckEdits;
        const Guid added[] = {color, broken, time, coordinate};
        for (const Guid& node : added) {
            const GraphNodeElement* element = canvas_->FindNodeElement(node);
            if (expect(element != nullptr && element->Content().bodyArrow,
                       "a node with an output has the preview arrow") &&
                !element->Content().bodyShown && canvas_->SetNodeBodyShown(node, true)) {
                ++edits;
            }
        }

        const auto pictureOf = [&](Guid node) noexcept { return nodePreviews_->FindPicture(node); };
        const auto hasBrush = [&](Guid node) noexcept {
            const SharedPtr<MaterialNodePicture> picture = pictureOf(node);
            return picture && picture->HasBrush();
        };
        expect(settle(), "the node previews are compiled and drawn");
        expect(hasBrush(color) && hasBrush(time) && hasBrush(coordinate),
               "nodes show their result");
        const SharedPtr<MaterialNodePicture> problem = pictureOf(broken);
        expect(problem && problem->HasProblem(), "a node with a missing input shows a warning");
        expect(!context.capture.IsBound() || context.capture.Execute(NodePreviewCapture),
               "the node previews can be captured");
        expect(SelfCheckNodeValue(context, coordinate),
               "the tooltip of a node preview shows the value under the cursor");

        const bool wasRealtime = nodePreviews_->IsRealtime();
        const bool toggled = commands_->Execute(MaterialEditorRealtimeNodesCommand);
        expect(toggled && nodePreviews_->IsRealtime() == !wasRealtime && settle() && hasBrush(time),
               "Realtime Nodes redraws the pictures");
        expect(commands_->Execute(MaterialEditorRealtimeNodesCommand) &&
                   nodePreviews_->IsRealtime() == wasRealtime,
               "Realtime Nodes can be turned back");
        const uint64 before = nodePreviews_->TranslationCount();
        expect(commands_->Execute(MaterialEditorRefreshPreviewsCommand) && settle() &&
                   nodePreviews_->TranslationCount() > before,
               "Force Refresh Previews makes the pictures again");
    }

    canvas_->ClearSelection();
    for (usize index = 0; index < edits; ++index) {
        expect(canvas_->UndoEdit(), "the node preview changes can be undone");
    }

    Update();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
