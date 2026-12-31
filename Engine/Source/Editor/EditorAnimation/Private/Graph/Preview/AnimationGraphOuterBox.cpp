#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphOuterBox.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPreview.h"
#include "AnimationGraphPreviewOuter.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::editor {

namespace animation_graph_outer_box {

constexpr TextLiteral TitleText = Loc("AnimationGraphEditor.PreviewIn.Title", "Animation Graph");
constexpr TextLiteral GraphText = Loc("AnimationGraphEditor.PreviewIn.Graph", "Preview In");
constexpr TextLiteral GraphToolTip =
    Loc("AnimationGraphEditor.PreviewIn.GraphToolTip",
        "The animation graph that the preview plays. This graph plays in one of its layers. If "
        "nothing is chosen, the preview plays this graph alone.");
constexpr TextLiteral LayerText = Loc("AnimationGraphEditor.PreviewIn.Layer", "Layer");
constexpr TextLiteral LayerToolTipText =
    Loc("AnimationGraphEditor.PreviewIn.LayerToolTip",
        "The Layer node that plays this graph in the preview.");
constexpr TextLiteral ChooseGraphFirstText = Loc("AnimationGraphEditor.PreviewIn.ChooseGraphFirst",
                                                 "Choose the animation graph to preview in first.");
constexpr TextLiteral NoLayersText =
    Loc("AnimationGraphEditor.PreviewIn.NoLayers",
        "The chosen animation graph has no Layer node that can play this graph.");

using PreviewRef = WeakPtr<AnimationGraphPreview>;

bool CanChooseGraph(const PreviewRef& weak) noexcept {
    const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
    return preview && preview->Outer().CanEdit();
}

bool CanChooseLayer(const PreviewRef& weak) noexcept {
    const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
    return CanChooseGraph(weak) && !preview->Outer().Graph().IsNull() &&
           !preview->Outer().Layers().IsEmpty();
}

// 목록에서 지금 적힌 Layer의 번호다. 목록에 없으면 비어 있다.
Optional<uint32> ReadLayer(const PreviewRef& weak) noexcept {
    const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
    const Span<const Name> layers = preview ? preview->Outer().Layers() : Span<const Name>();
    for (uint32 index = 0; index < layers.Size(); ++index) {
        if (layers[index] == preview->Outer().Layer()) {
            return index;
        }
    }

    return {};
}

Text LayerToolTip(const PreviewRef& weak) noexcept {
    const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
    if (!preview || preview->Outer().Graph().IsNull()) {
        return Text(ChooseGraphFirstText);
    }

    return preview->Outer().Layers().IsEmpty() ? Text(NoLayersText) : Text(LayerToolTipText);
}

} // namespace animation_graph_outer_box

AnimationGraphOuterBox::AnimationGraphOuterBox(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator), cells_(allocator) {
}

AnimationGraphOuterBox::~AnimationGraphOuterBox() noexcept {
    Release();
}

Result<void> AnimationGraphOuterBox::Initialize(Args&& args) noexcept {
    if (area_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.preview || !args.ui.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto area = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, args.ui.shaper);
    if (!lines || !area) {
        return Result<void>::Failure(!lines ? lines.Error() : area.Error());
    }

    args_ = Move(args);
    lines_ = Move(lines.Value());
    seen_ = args_.preview->Outer().Revision();
    Result<void> built = BuildGraph();
    built = built ? BuildLayer() : Move(built);
    built = built ? area.Value()->Initialize(
                        {.title = Text(animation_graph_outer_box::TitleText), .body = lines_})
                  : Move(built);
    built = built ? TryAddChild(area.Value()) : Move(built);
    if (built) {
        area_ = Move(area.Value());
    }

    return built;
}

Result<SharedPtr<ui::Element>>
AnimationGraphOuterBox::MakeLine(const TextLiteral& name, const SharedPtr<ui::Element>& value,
                                 Delegate<Text()>&& toolTip) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto label = cells_.MakeText(
        allocator_, args_.ui,
        Delegate<Text()>::CreateLambda([shown = &name]() noexcept { return Text(*shown); }));
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!label || !line) {
        return Made::Failure(!label ? label.Error() : line.Error());
    }

    // 아래에 있는 설정의 줄과 같은 나눔과 여백이다.
    const Vec4 padding = FindMetric(ui::PropertyGridValuePaddingMetric);
    Result<void> added = line.Value()->TryAddSlot(
        label.Value(), {.rule = ui::StackSizeRule::Fill,
                        .weight = 1.0f - ui::PropertyGridValueColumnRatio,
                        .before = FindMetric(ui::PropertyGridExpanderPaddingMetric) +
                                  FindMetric(ui::PropertyGridNamePaddingMetric),
                        .alignment = ui::StackAlignment::Center});
    if (added) {
        added = line.Value()->TryAddSlot(value, {.rule = ui::StackSizeRule::Fill,
                                                 .weight = ui::PropertyGridValueColumnRatio,
                                                 .before = padding.x,
                                                 .after = padding.z,
                                                 .crossBefore = padding.y,
                                                 .crossAfter = padding.w,
                                                 .alignment = ui::StackAlignment::Center});
    }

    if (added) {
        added = AnimationCells::SetToolTip(*line.Value(), allocator_, args_.ui, Move(toolTip));
    }

    return added ? Made::Success(Move(line.Value())) : Made::Failure(added.Error());
}

Result<void> AnimationGraphOuterBox::BuildGraph() noexcept {
    using namespace animation_graph_outer_box;
    const PreviewRef weak = args_.preview;
    auto box = InspectorAssetEntryBox::Make(
        allocator_, args_.ui,
        {.allowedType = ObjectTypeIdOf<AnimationGraph>(),
         .current = Delegate<AssetId()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
             return preview ? preview->Outer().Graph() : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([weak](AssetId graph) noexcept {
             if (const SharedPtr<AnimationGraphPreview> preview = weak.Lock()) {
                 preview->ChooseOuterGraph(graph);
             }
         }),
         .enabled =
             Delegate<bool()>::CreateLambda([weak]() noexcept { return CanChooseGraph(weak); }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda([weak](AssetId graph) noexcept {
             const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
             return preview && preview->Outer().CanUse(graph);
         })});
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    graphBox_ = Move(box.Value());
    if (auto followed = cells_.Follow(
            graphBox_, Delegate<void()>::CreateLambda(
                           [shown = graphBox_.Get()]() noexcept { (void)shown->Refresh(); }));
        !followed) {
        return followed;
    }

    auto line =
        MakeLine(GraphText, graphBox_,
                 Delegate<Text()>::CreateLambda([]() noexcept { return Text(GraphToolTip); }));
    return line ? lines_->TryAddSlot(line.Value(), ui::Auto) : Result<void>::Failure(line.Error());
}

Result<void> AnimationGraphOuterBox::BuildLayer() noexcept {
    using namespace animation_graph_outer_box;
    const PreviewRef weak = args_.preview;
    const AnimationGraphPreviewOuter& outer = args_.preview->Outer();
    Array<Text> options(allocator_);
    for (const Name layer : outer.Layers()) {
        if (auto added = options.TryPushBack(args_.preview->NameText(layer)); !added) {
            return added;
        }
    }

    // 그 그래프에 없는 이름이 적혀 있으면 그대로 보인다. 까닭은 viewport의 안내 글이 말한다.
    const Array<Text>& shown = options;
    auto box = cells_.MakeChoice(
        allocator_, args_.ui,
        {.options = shown.View(),
         .read = Delegate<Optional<uint32>()>::CreateLambda(
             [weak]() noexcept { return ReadLayer(weak); }),
         .emptyText = args_.preview->NameText(outer.Layer()),
         .write = Delegate<void(uint32)>::CreateLambda([weak](uint32 index) noexcept {
             const SharedPtr<AnimationGraphPreview> preview = weak.Lock();
             if (preview && index < preview->Outer().Layers().Size()) {
                 preview->ChooseOuterLayer(preview->Outer().Layers()[index]);
             }
         }),
         .enabled =
             Delegate<bool()>::CreateLambda([weak]() noexcept { return CanChooseLayer(weak); })});
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto line = MakeLine(LayerText, box.Value(), Delegate<Text()>::CreateLambda([weak]() noexcept {
                             return animation_graph_outer_box::LayerToolTip(weak);
                         }));
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    if (auto added = lines_->TryAddSlot(line.Value(), ui::Auto); !added) {
        return added;
    }

    if (layerLine_) {
        (void)lines_->RemoveSlot(*layerLine_);
    }

    layerLine_ = Move(line.Value());
    layerBox_ = Move(box.Value());
    return Result<void>::Success();
}

Text AnimationGraphOuterBox::LayerToolTip() const noexcept {
    return animation_graph_outer_box::LayerToolTip(args_.preview);
}

bool AnimationGraphOuterBox::NeedsUpdate() const noexcept {
    return area_ && args_.preview && args_.preview->Outer().Revision() != seen_;
}

void AnimationGraphOuterBox::Update() noexcept {
    if (!NeedsUpdate()) {
        return;
    }

    seen_ = args_.preview->Outer().Revision();
    // 바뀌는 일이 드물어 목록이 같은지 견주지 않는다.
    if (auto built = BuildLayer(); !built) {
        Log::Warning(LogEditorAnimation, "The preview layers could not be listed ({Error})",
                     ErrorCodeName(built.Error()));
    }

    cells_.Refresh();
}

void AnimationGraphOuterBox::Release() noexcept {
    cells_.Clear();
    args_.preview.Reset();
}

Vec2 AnimationGraphOuterBox::ComputeDesiredSize(float) const noexcept {
    return area_ ? area_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationGraphOuterBox::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return area_ ? area_->ArrangeIfNeeded(
                       geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
