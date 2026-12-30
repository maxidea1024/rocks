#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCommands.h"

#include "Apply/MaterialApplyFlow.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionOutputs.h"
#include "GraphTools/MaterialGraphTools.h"
#include "GraphTools/MaterialNodeActions.h"
#include "NodePreviews/MaterialNodePreviews.h"
#include "NodePreviews/MaterialNodeViewing.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// Search 명령이다.
ui::CommandAction MaterialSearchAction(const MaterialEditorCommandTargets& targets) noexcept {
    return {.execute = Delegate<void()>::CreateLambda(
                [docks = targets.docks, find = targets.find]() noexcept {
                    if (const SharedPtr<GraphFindResults> results =
                            OpenMaterialFindResults(docks, find)) {
                        results->FocusSearch();
                    }
                }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [canvas = targets.canvas, docks = targets.docks, find = targets.find]() noexcept {
                    return LockOpenGraphCanvas(canvas) && docks.Lock() && find.Lock();
                })};
}

} // namespace

ui::CommandAction MaterialTabToggle(const WeakPtr<ui::DockManager>& docks,
                                    StringView tab) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([docks, tab]() noexcept {
                const SharedPtr<ui::DockManager> area = docks.Lock();
                if (!area) {
                    return;
                }

                const bool open = area->IsOpenInGroup(tab);
                const Result<void> toggled = open ? area->CloseInGroup(tab) : area->InvokeTab(tab);
                if (!toggled) {
                    Log::Error(LogEditorMaterial, "The tab {Tab} could not be {Action} ({Error})",
                               tab, open ? "closed" : "opened", ErrorCodeName(toggled.Error()));
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [docks]() noexcept { return static_cast<bool>(docks.Lock()); }),
            .isChecked = Delegate<bool()>::CreateLambda([docks, tab]() noexcept {
                const SharedPtr<ui::DockManager> area = docks.Lock();
                return area && area->IsOpenInGroup(tab);
            })};
}

ui::CommandAction MaterialApplyAction(const WeakPtr<MaterialApplyFlow>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialApplyFlow> flow = weak.Lock()) {
                    flow->Apply();
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->HasUnapplied();
            })};
}

namespace {

ui::CommandAction MaterialLivePreviewAction(const WeakPtr<MaterialApplyFlow>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialApplyFlow> flow = weak.Lock()) {
                    flow->SetLive(!flow->IsLive());
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->IsStarted();
            }),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialApplyFlow> flow = weak.Lock();
                return flow && flow->IsLive();
            })};
}

SharedPtr<MaterialNodePreviews>
LockNodePreviews(const WeakPtr<MaterialNodePreviews>& weak) noexcept {
    SharedPtr<MaterialNodePreviews> previews = weak.Lock();
    return previews && previews->IsStarted() ? previews : SharedPtr<MaterialNodePreviews>{};
}

Delegate<bool()> HasNodePreviews(const WeakPtr<MaterialNodePreviews>& weak) noexcept {
    return Delegate<bool()>::CreateLambda(
        [weak]() noexcept { return static_cast<bool>(LockNodePreviews(weak)); });
}

ui::CommandAction MaterialRealtimeNodesAction(const WeakPtr<MaterialNodePreviews>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialNodePreviews> previews = LockNodePreviews(weak)) {
                    previews->SetRealtime(!previews->IsRealtime());
                }
            }),
            .canExecute = HasNodePreviews(weak),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialNodePreviews> previews = LockNodePreviews(weak);
                return previews && previews->IsRealtime();
            })};
}

ui::CommandAction
MaterialAllNodePreviewsAction(const WeakPtr<MaterialNodePreviews>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialNodePreviews> previews = LockNodePreviews(weak)) {
                    previews->SetShowsAllChanges(!previews->ShowsAllChanges());
                }
            }),
            .canExecute = HasNodePreviews(weak),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialNodePreviews> previews = LockNodePreviews(weak);
                return previews && previews->ShowsAllChanges();
            })};
}

ui::CommandAction
MaterialRefreshPreviewsAction(const WeakPtr<MaterialNodePreviews>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialNodePreviews> previews = LockNodePreviews(weak)) {
                    previews->RefreshAll();
                }
            }),
            .canExecute = HasNodePreviews(weak)};
}

ui::CommandAction
MaterialPreviewHoveredNodeAction(const MaterialEditorCommandTargets& targets) noexcept {
    return {.execute = Delegate<void()>::CreateLambda(
                [canvas = targets.canvas, viewing = targets.viewing]() noexcept {
                    const SharedPtr<GraphCanvas> shown = LockOpenGraphCanvas(canvas);
                    const SharedPtr<MaterialNodeViewing> target = viewing.Lock();
                    if (shown && target) {
                        const Optional<Guid>& hovered = shown->HoveredNode();
                        target->Toggle(hovered ? *hovered : Guid{});
                    }
                }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [canvas = targets.canvas, viewing = targets.viewing]() noexcept {
                    const SharedPtr<MaterialNodeViewing> target = viewing.Lock();
                    return LockOpenGraphCanvas(canvas) && target && target->IsAvailable();
                })};
}

SharedPtr<MaterialGraphTools> LockGraphTools(const WeakPtr<MaterialGraphTools>& weak) noexcept {
    SharedPtr<MaterialGraphTools> tools = weak.Lock();
    return tools && tools->IsStarted() ? tools : SharedPtr<MaterialGraphTools>{};
}

// 정리 도구의 편집 명령이다.
ui::CommandAction MaterialGraphToolAction(const WeakPtr<MaterialGraphTools>& weak,
                                          void (MaterialGraphTools::*run)() noexcept,
                                          bool (MaterialGraphTools::*canRun)()
                                              const noexcept) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak, run]() noexcept {
                if (const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak)) {
                    (tools.Get()->*run)();
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak, canRun]() noexcept {
                const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                return tools && (tools.Get()->*canRun)();
            })};
}

ui::CommandAction
MaterialHideUnconnectedPinsAction(const WeakPtr<MaterialGraphTools>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak)) {
                    tools->SetHidesUnconnectedPins(!tools->HidesUnconnectedPins());
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [weak]() noexcept { return static_cast<bool>(LockGraphTools(weak)); }),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                return tools && tools->HidesUnconnectedPins();
            })};
}

ui::CommandAction MaterialHideUnrelatedAction(const WeakPtr<MaterialGraphTools>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak)) {
                    tools->SetHidesUnrelated(!tools->Unrelated().IsHiding());
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [weak]() noexcept { return static_cast<bool>(LockGraphTools(weak)); }),
            .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                return tools && tools->Unrelated().IsHiding();
            })};
}

// Hide Unrelated의 옵션 토글 하나다.
struct UnrelatedOption {
    bool (GraphHideUnrelated::*isOn)() const noexcept;
    void (GraphHideUnrelated::*set)(bool) noexcept;
    // Focus Whole Chain이 켜져 있어야 쓸 수 있다.
    bool needsChain = false;
};

ui::CommandAction MaterialUnrelatedOptionAction(const WeakPtr<MaterialGraphTools>& weak,
                                                const UnrelatedOption& option) noexcept {
    // 멤버 함수 포인터는 macOS·Linux ABI에서 16 byte라 option을 통째로 담으면 Delegate의 inline
    // 저장을 넘는다. 쓰는 것만 담는다.
    return {.execute = Delegate<void()>::CreateLambda(
                [weak, isOn = option.isOn, set = option.set]() noexcept {
                    if (const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak)) {
                        GraphHideUnrelated& unrelated = tools->Unrelated();
                        (unrelated.*set)(!(unrelated.*isOn)());
                    }
                }),
            .canExecute =
                Delegate<bool()>::CreateLambda([weak, needsChain = option.needsChain]() noexcept {
                    const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                    return tools && (!needsChain || tools->Unrelated().FocusesChain());
                }),
            .isChecked = Delegate<bool()>::CreateLambda([weak, isOn = option.isOn]() noexcept {
                const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                return tools && (tools->Unrelated().*isOn)();
            })};
}

// Preview State의 값 하나다. 품질과 기능 등급은 고르고 Hide Disabled는 뒤집는다.
struct PreviewStateQuality {
    Guid command;
    material::MaterialQualityLevel quality;
};

constexpr PreviewStateQuality PreviewStateQualities[] = {
    {MaterialEditorQualityAllCommand, material::MaterialQualityLevel::None},
    {MaterialEditorQualityEpicCommand, material::MaterialQualityLevel::Epic},
    {MaterialEditorQualityHighCommand, material::MaterialQualityLevel::High},
    {MaterialEditorQualityMediumCommand, material::MaterialQualityLevel::Medium},
    {MaterialEditorQualityLowCommand, material::MaterialQualityLevel::Low},
};

struct PreviewStateTier {
    Guid command;
    MaterialPreviewTier tier;
};

constexpr PreviewStateTier PreviewStateTiers[] = {
    {MaterialEditorTierAllCommand, MaterialPreviewTier::All},
    {MaterialEditorTierMobileCommand, MaterialPreviewTier::Mobile},
    {MaterialEditorTierSm5Command, MaterialPreviewTier::Sm5},
    {MaterialEditorTierSm6Command, MaterialPreviewTier::Sm6},
};

// apply(state)로 고르고 isOn(state)로 체크를 정한다.
template <typename Apply, typename IsOn>
ui::CommandAction MaterialPreviewStateAction(const WeakPtr<MaterialGraphTools>& weak, Apply apply,
                                             IsOn isOn) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak, apply]() noexcept {
                if (const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak)) {
                    apply(tools->PreviewState());
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [weak]() noexcept { return static_cast<bool>(LockGraphTools(weak)); }),
            .isChecked = Delegate<bool()>::CreateLambda([weak, isOn]() noexcept {
                const SharedPtr<MaterialGraphTools> tools = LockGraphTools(weak);
                return tools && isOn(tools->PreviewState().Choice());
            })};
}

Result<void> MapPreviewStateCommands(ui::CommandList& list,
                                     const WeakPtr<MaterialGraphTools>& tools) noexcept {
    for (const PreviewStateQuality& row : PreviewStateQualities) {
        const material::MaterialQualityLevel quality = row.quality;
        if (auto mapped = list.Map(
                row.command,
                MaterialPreviewStateAction(
                    tools,
                    [quality](MaterialPreviewState& state) noexcept { state.SetQuality(quality); },
                    [quality](const MaterialGraphChoice& choice) noexcept {
                        return choice.quality == quality;
                    }));
            !mapped) {
            return mapped;
        }
    }

    for (const PreviewStateTier& row : PreviewStateTiers) {
        const MaterialPreviewTier tier = row.tier;
        if (auto mapped = list.Map(
                row.command,
                MaterialPreviewStateAction(
                    tools, [tier](MaterialPreviewState& state) noexcept { state.SetTier(tier); },
                    [tier](const MaterialGraphChoice& choice) noexcept {
                        return choice.tier == tier;
                    }));
            !mapped) {
            return mapped;
        }
    }

    return list.Map(MaterialEditorHideDisabledCommand,
                    MaterialPreviewStateAction(
                        tools,
                        [](MaterialPreviewState& state) noexcept {
                            state.SetHidesDisabled(!state.Choice().followsStaticSwitches);
                        },
                        [](const MaterialGraphChoice& choice) noexcept {
                            return choice.followsStaticSwitches;
                        }));
}

// Clean Graph와 Hide Unrelated의 명령을 매핑한다.
Result<void> MapGraphToolCommands(ui::CommandList& list,
                                  const WeakPtr<MaterialGraphTools>& tools) noexcept {
    Result<void> mapped = list.Map(MaterialEditorCleanUpCommand,
                                   MaterialGraphToolAction(tools, &MaterialGraphTools::CleanUp,
                                                           &MaterialGraphTools::CanCleanUp));
    if (mapped) {
        mapped = list.Map(MaterialEditorFixSamplersCommand,
                          MaterialGraphToolAction(tools, &MaterialGraphTools::FixSamplers,
                                                  &MaterialGraphTools::CanFixSamplers));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorHideUnconnectedPinsCommand,
                          MaterialHideUnconnectedPinsAction(tools));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorHideUnrelatedCommand, MaterialHideUnrelatedAction(tools));
    }

    if (mapped) {
        mapped =
            list.Map(MaterialEditorLockNodeStateCommand,
                     MaterialUnrelatedOptionAction(tools, {.isOn = &GraphHideUnrelated::IsLocked,
                                                           .set = &GraphHideUnrelated::SetLocked}));
    }

    if (mapped) {
        mapped = list.Map(
            MaterialEditorFocusWholeChainCommand,
            MaterialUnrelatedOptionAction(tools, {.isOn = &GraphHideUnrelated::FocusesChain,
                                                  .set = &GraphHideUnrelated::SetFocusesChain}));
    }

    if (mapped) {
        mapped = list.Map(
            MaterialEditorSelectFocusedNodesCommand,
            MaterialUnrelatedOptionAction(tools, {.isOn = &GraphHideUnrelated::SelectsRelated,
                                                  .set = &GraphHideUnrelated::SetSelectsRelated,
                                                  .needsChain = true}));
    }

    return mapped;
}

// 고른 노드에 하는 명령을 매핑한다.
Result<void> MapNodeActionCommands(ui::CommandList& list,
                                   const WeakPtr<MaterialNodeActions>& weak) noexcept {
    for (usize index = 0; index < static_cast<usize>(MaterialNodeAction::Count); ++index) {
        const MaterialNodeAction action = static_cast<MaterialNodeAction>(index);
        if (auto mapped =
                list.Map(MaterialNodeActionInfoOf(action).command,
                         {.execute = Delegate<void()>::CreateLambda([weak, action]() noexcept {
                              if (const SharedPtr<MaterialNodeActions> actions = weak.Lock()) {
                                  actions->Run(action);
                              }
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda([weak, action]() noexcept {
                              const SharedPtr<MaterialNodeActions> actions = weak.Lock();
                              return actions && actions->CanRun(action);
                          })});
            !mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

} // namespace

SharedPtr<GraphFindResults>
OpenMaterialFindResults(const WeakPtr<ui::DockManager>& docks,
                        const WeakPtr<GraphFindResults>& find) noexcept {
    const SharedPtr<ui::DockManager> area = docks.Lock();
    SharedPtr<GraphFindResults> results = find.Lock();
    if (!area || !results) {
        return {};
    }

    if (auto opened = area->InvokeTab(MaterialEditorFindResultsTab); !opened) {
        Log::Error(LogEditorMaterial, "The Find Results tab could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return {};
    }

    return results;
}

namespace {

// Home이 갈 함수 출력 노드와 그 그래프다.
struct FunctionHome {
    Guid graph{};
    Guid node{};
};

// 보고 있는 노드가 출력이면 그것, 아니면 첫 출력이다(UE bLastPreviewed).
Optional<FunctionHome> FindFunctionHome(GraphCanvas& canvas,
                                        const MaterialNodeViewing& viewing) noexcept {
    if (!canvas.Model()) {
        return {};
    }

    auto read = canvas.Model()->Read();
    if (!read) {
        return {};
    }

    Optional<FunctionHome> home;
    const NamePool& names = read.Value().Registry().Names();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!IsMaterialFunctionOutput(names, node.type)) {
                continue;
            }

            if (node.id == viewing.ViewedNode()) {
                return FunctionHome{graph.id, node.id};
            }

            if (node.id == viewing.DefaultNode()) {
                home = FunctionHome{graph.id, node.id};
            }
        }
    }

    return home;
}

} // namespace

Result<SharedPtr<ui::CommandList>> MakeMaterialEditorCommandList(
    Allocator& allocator, SharedPtr<ui::CommandSet> set, const ui::BindingManager& bindings,
    const MaterialEditorCommandTargets& targets, Name outputType) noexcept {
    if (!set || !outputType.IsValid() || outputType.IsNone()) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!made) {
        return Result<SharedPtr<ui::CommandList>>::Failure(made.Error());
    }

    const WeakPtr<GraphCanvas>& canvas = targets.canvas;
    const WeakPtr<MaterialNodeViewing>& viewing = targets.viewing;
    // Home의 canExecute가 셋 공유 소유를 쥔다(목록이 부서질 때 함께 놓는다 — 목록은 셋을 참조로
    // 쥔다).
    ui::CommandList& list = *made.Value();
    auto goHome =
        Delegate<void()>::TryCreateLambda(allocator, [canvas, viewing, outputType]() noexcept {
            if (const SharedPtr<GraphCanvas> locked = LockOpenGraphCanvas(canvas)) {
                const SharedPtr<MaterialNodeViewing> viewed = viewing.Lock();
                (void)GoMaterialEditorHome(*locked, outputType, viewed.Get());
            }
        });
    if (!goHome) {
        return Result<SharedPtr<ui::CommandList>>::Failure(goHome.Error());
    }

    Result<void> mapped =
        list.Map(MaterialEditorHomeCommand,
                 {.execute = Move(goHome.Value()),
                  .canExecute = Delegate<bool()>::CreateLambda([canvas, set]() noexcept {
                      return static_cast<bool>(LockOpenGraphCanvas(canvas));
                  })});
    if (mapped) {
        mapped = list.Map(MaterialEditorCurveWiresCommand,
                          GraphWireShapeAction(canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorLineWiresCommand,
                          GraphWireShapeAction(canvas, GraphWireShape::Line));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorSearchCommand, MaterialSearchAction(targets));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorStatsCommand,
                          MaterialTabToggle(targets.docks, MaterialEditorStatsTab));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorPlatformStatsCommand,
                          MaterialTabToggle(targets.docks, MaterialEditorPlatformStatsTab));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorApplyCommand, MaterialApplyAction(targets.apply));
    }

    if (mapped) {
        mapped =
            list.Map(MaterialEditorLivePreviewCommand, MaterialLivePreviewAction(targets.apply));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorRealtimeNodesCommand,
                          MaterialRealtimeNodesAction(targets.previews));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorAllNodePreviewsCommand,
                          MaterialAllNodePreviewsAction(targets.previews));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorRefreshPreviewsCommand,
                          MaterialRefreshPreviewsAction(targets.previews));
    }

    if (mapped) {
        mapped = list.Map(MaterialEditorPreviewHoveredNodeCommand,
                          MaterialPreviewHoveredNodeAction(targets));
    }

    if (mapped) {
        mapped = MapGraphToolCommands(list, targets.tools);
    }

    if (mapped) {
        mapped = MapPreviewStateCommands(list, targets.tools);
    }

    if (mapped) {
        mapped = MapNodeActionCommands(list, targets.actions);
    }

    if (!mapped) {
        return Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
    }

    return Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()));
}

bool GoMaterialEditorHome(GraphCanvas& canvas, Name outputType,
                          const MaterialNodeViewing* viewing) noexcept {
    if (viewing != nullptr && !(viewing->DefaultNode() == Guid{})) {
        if (const Optional<FunctionHome> home = FindFunctionHome(canvas, *viewing)) {
            const Guid nodes[] = {home->node};
            return canvas.ShowNodes(home->graph, nodes);
        }
    }

    const Name homeTypes[] = {outputType};
    return GoToGraphHome(canvas, homeTypes);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
