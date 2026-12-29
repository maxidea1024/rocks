#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLayerIssue.h"

#include "../../AssetName.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_layer_issue {

constexpr TextLiteral MissingAssetText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerMissingAsset", "The chosen graph");
constexpr TextLiteral NoLayerText = Loc("AnimationGraphEditor.PreviewParameters.LayerNoLayer",
                                        "The playing graph does not have this Layer node");
constexpr TextLiteral ExtraInputText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerExtraInput",
        "{Graph} takes the pose {Input}, but this node does not have that input");
constexpr TextLiteral MissingParameterText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerMissingParameter",
        "{Graph} does not have the parameter {Parameter} that this node sets");
constexpr TextLiteral ParameterTypeText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerParameterType",
        "The parameter {Parameter} of {Graph} has another type than the pin of this node");
constexpr TextLiteral SkeletonText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerSkeleton", "{Graph} is for another skeleton");
constexpr TextLiteral RecursiveText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerRecursive",
        "{Graph} calls a graph that this node is in, so the layer cannot play it");
constexpr TextLiteral TooDeepText =
    Loc("AnimationGraphEditor.PreviewParameters.LayerTooDeep",
        "With {Graph}, animation graphs call each other too deeply");
constexpr TextLiteral TooManyText = Loc("AnimationGraphEditor.PreviewParameters.LayerTooMany",
                                        "With {Graph}, too many animation graphs play at once");
constexpr TextLiteral RejectedText = Loc("AnimationGraphEditor.PreviewParameters.LayerRejected",
                                         "{Graph} could not be used ({Error})");
constexpr TextLiteral LoadFailedText = Loc("AnimationGraphEditor.PreviewParameters.LayerLoadFailed",
                                           "{Graph} could not be loaded ({Error})");

Text GraphText(EditorPackageSet& packages, AssetId graph, Allocator& allocator) noexcept {
    String name(allocator);
    return ReadAssetName(packages, graph, name, allocator) ? Text::FromValue(name.View())
                                                           : Text(MissingAssetText);
}

} // namespace animation_graph_layer_issue

Text AnimationGraphLayerIssueText(EditorPackageSet& packages, const AnimationGraphLayerIssue& issue,
                                  Allocator& allocator) noexcept {
    using namespace animation_graph_layer_issue;
    const Text graph = GraphText(packages, issue.graph, allocator);
    if (issue.isLoadFailed || issue.error != ErrorCode::None) {
        const TextLiteral& text = issue.isLoadFailed ? LoadFailedText : RejectedText;
        const Text error = Text::FromValue(ErrorCodeName(issue.error));
        return text.Format({{"Graph", graph}, {"Error", error}});
    }

    switch (issue.status) {
    case AnimationLayerStatus::ExtraInput: {
        const Text input = ReadNameText(packages, issue.name);
        return ExtraInputText.Format({{"Graph", graph}, {"Input", input}});
    }
    case AnimationLayerStatus::MissingParameter: {
        const Text parameter = ReadNameText(packages, issue.name);
        return MissingParameterText.Format({{"Graph", graph}, {"Parameter", parameter}});
    }
    case AnimationLayerStatus::ParameterType: {
        const Text parameter = ReadNameText(packages, issue.name);
        return ParameterTypeText.Format({{"Graph", graph}, {"Parameter", parameter}});
    }
    case AnimationLayerStatus::Skeleton:
        return SkeletonText.Format({{"Graph", graph}});
    case AnimationLayerStatus::Recursive:
        return RecursiveText.Format({{"Graph", graph}});
    case AnimationLayerStatus::TooDeep:
        return TooDeepText.Format({{"Graph", graph}});
    case AnimationLayerStatus::TooMany:
        return TooManyText.Format({{"Graph", graph}});
    case AnimationLayerStatus::NotFound:
    case AnimationLayerStatus::Accepted:
        break;
    }

    return Text(NoLayerText);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
