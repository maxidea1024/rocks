#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeViewing.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionOutputs.h"
#include "../NodeTitles/MaterialAssetTitles.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewRead.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Text/PlainLabel.h>

// 뷰포트로 보는 노드 고르기다(Docs/Design/MaterialEditor 12.5b절 MED51).
namespace rocks::editor {

namespace {

constexpr TextLiteral NodeViewingBannerText =
    Loc("MaterialEditor.NodeViewing.Banner", "Previewing: {Name}",
        {.note = "A bar over the preview viewport. Name is the title of a graph node."});
constexpr StringView BreakAttributesTypeName = "Material.BreakAttributes";
constexpr StringView StaticBoolTypeName = "Material.StaticBool";
constexpr StringView StaticBoolParameterTypeName = "Material.StaticBoolParameter";

bool IsNodeType(const NamePool& names, Name type, StringView name) noexcept {
    const auto found = names.TryFind(name);
    return found && found.Value() == type;
}

} // namespace

MaterialNodeViewing::MaterialNodeViewing(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), title_(allocator) {
}

bool MaterialNodeViewing::IsViewable(const NamePool& names,
                                     const nodegraph::GraphNode& node) const noexcept {
    // 함수의 출력 노드에는 출력 핀이 없지만, 보이면 그 입력에 이은 값이다.
    if (IsNodeType(names, node.type, nodegraph::RerouteNodeTypeName) ||
        IsMaterialFunctionOutput(names, node.type)) {
        return true;
    }

    const material::MaterialNodeDefinition* definition = args_.catalog.Find(node.type);
    if (definition == nullptr ||
        IsNodeType(names, node.type, material::MaterialOutputNodeTypeName)) {
        return false;
    }

    if (definition->dynamicPins != nullptr) {
        return true;
    }

    for (const material::MaterialPinDefinition& pin : definition->pins) {
        if (pin.direction == nodegraph::PinDirection::Output) {
            return true;
        }
    }

    return false;
}

const nodegraph::Graph* MaterialNodeViewing::GraphOf(const nodegraph::GraphReadView& view,
                                                     Guid node) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (view.FindNode(graph, node) != nullptr) {
            return &graph;
        }
    }

    return nullptr;
}

Result<Optional<Guid>> MaterialNodeViewing::Find(Guid node, bool followsBreak,
                                                 String& title) const noexcept {
    using FindResult = Result<Optional<Guid>>;
    if (!args_.model || node == Guid{}) {
        return FindResult::Success({});
    }

    auto read = args_.model->Read();
    if (!read) {
        return FindResult::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = GraphOf(view, node);
    const nodegraph::GraphNode* found = graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    const NamePool& names = read.Value().Registry().Names();
    if (found == nullptr || !IsViewable(names, *found)) {
        return FindResult::Success({});
    }

    if (followsBreak && IsNodeType(names, found->type, BreakAttributesTypeName)) {
        for (const nodegraph::GraphEdge& edge : graph->edges) {
            if (!(edge.toNode == node)) {
                continue;
            }

            // 이어진 노드를 볼 수 없으면 Break 자신을 본다(까닭이 진단에 나온다).
            const nodegraph::GraphNode* source = view.FindNode(*graph, edge.fromNode);
            if (source != nullptr && IsViewable(names, *source)) {
                found = source;
            }

            break;
        }
    }

    nodegraph::GraphNodeTitle shown(allocator_);
    if (auto named = args_.titles ? args_.titles->Read(view, *found, shown)
                                  : nodegraph::ReadGraphNodeTitle(view, *found, allocator_, shown);
        !named) {
        return FindResult::Failure(named.Error());
    }

    title = Move(shown.name);

    return FindResult::Success(found->id);
}

bool MaterialNodeViewing::CanView(Guid node) const noexcept {
    String title(allocator_);
    const auto found = Find(node, false, title);
    return found && found.Value().HasValue();
}

bool MaterialNodeViewing::HasMenuEntry(Guid node) const noexcept {
    if (!args_.model) {
        return false;
    }

    auto read = args_.model->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = GraphOf(view, node);
    const nodegraph::GraphNode* found = graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    const NamePool& names = read.Value().Registry().Names();
    return found != nullptr && IsViewable(names, *found) &&
           !IsNodeType(names, found->type, StaticBoolTypeName) &&
           !IsNodeType(names, found->type, StaticBoolParameterTypeName);
}

bool MaterialNodeViewing::IsAvailable() const noexcept {
    return args_.model && args_.isAvailable.Execute();
}

void MaterialNodeViewing::Toggle(Guid node) noexcept {
    if (!IsAvailable()) {
        return;
    }

    String title(allocator_);
    const auto found = Find(node, true, title);
    if (!found) {
        Log::Warning(LogEditorMaterial, "The node could not be shown in the preview ({Error})",
                     ErrorCodeName(found.Error()));
        return;
    }

    const Guid target = found.Value().HasValue() ? *found.Value() : Guid{};
    seenRevision_ = args_.readRevision.Execute();
    seenNames_ = NamesRevision();
    if (target == Guid{} || target == viewed_ || target == default_) {
        Stop();
        return;
    }

    (void)Show(target, Move(title));
}

void MaterialNodeViewing::Stop() noexcept {
    (void)Show(default_, String(allocator_));
}

void MaterialNodeViewing::FollowDefault() noexcept {
    if (!args_.readDefault.IsBound()) {
        return;
    }

    const bool showsDefault = viewed_ == Guid{} || viewed_ == default_;
    if (const uint64 revision = args_.readRevision.Execute(); revision != defaultRevision_) {
        defaultRevision_ = revision;
        default_ = args_.readDefault.Execute(default_);
    }

    if (!IsAvailable()) {
        offeredDefault_ = {};
    } else if (showsDefault && !(viewed_ == default_) && !(offeredDefault_ == default_)) {
        offeredDefault_ = default_;
        (void)Show(default_, String(allocator_));
    }
}

bool MaterialNodeViewing::IsViewing(Guid node) const noexcept {
    if (viewed_ == Guid{}) {
        return false;
    }

    String title(allocator_);
    const auto found = Find(node, true, title);
    return found && found.Value().HasValue() && *found.Value() == viewed_;
}

uint64 MaterialNodeViewing::NamesRevision() const noexcept {
    return args_.titles ? args_.titles->Revision() : 0;
}

void MaterialNodeViewing::Update() noexcept {
    if (!args_.model) {
        return;
    }

    FollowDefault();
    if (viewed_ == Guid{}) {
        return;
    }

    if (!IsAvailable()) {
        (void)Show({}, String(allocator_));
        return;
    }

    const uint64 revision = args_.readRevision.Execute();
    if (viewed_ == default_) {
        // FollowDefault가 노드가 남아 있는지 이미 보았다. 보던 출력이 첫 출력이 됐으면 띠를 지운다.
        if (!title_.IsEmpty() && revision != seenRevision_) {
            seenRevision_ = revision;
            Stop();
        }

        return;
    }

    const uint64 names = NamesRevision();
    if (revision == seenRevision_ && names == seenNames_) {
        return;
    }

    String title(allocator_);
    const auto found = Find(viewed_, false, title);
    if (!found) {
        // 노드가 사라졌을 수 있으므로 다음 프레임에 다시 본다.
        if (revision != failedRevision_) {
            failedRevision_ = revision;
            Log::Warning(LogEditorMaterial, "The previewed node could not be read ({Error})",
                         ErrorCodeName(found.Error()));
        }

        return;
    }

    seenRevision_ = revision;
    seenNames_ = names;
    if (found.Value().HasValue()) {
        (void)Show(viewed_, Move(title));
    } else {
        Stop();
    }
}

void MaterialNodeViewing::Release() noexcept {
    viewed_ = {};
    default_ = {};
    title_.Clear();
    args_.show = {};
    args_.readDefault = {};
    args_.model.Reset();
}

bool MaterialNodeViewing::Show(Guid node, String&& title) noexcept {
    if (node == viewed_ && title.View() == title_.View()) {
        return true;
    }

    const Text banner =
        node == Guid{} || node == default_
            ? Text()
            : Text::Format(Text(NodeViewingBannerText),
                           {{"Name", ui::BlankIfEmpty(Text::FromValue(title.View()))}});
    if (!args_.show.Execute(node, banner)) {
        return false;
    }

    viewed_ = node;
    title_ = Move(title);
    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
