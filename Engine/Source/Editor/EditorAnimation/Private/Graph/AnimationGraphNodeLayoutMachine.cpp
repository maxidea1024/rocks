#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Details/AnimationCells.h"
#include "AnimationGraphNodeActions.h"
#include "AnimationGraphNodeLayout.h"

#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <AnimationGraphTools/AnimationStateMachineEdits.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 상태 기계의 전이와 별칭의 줄이다(Docs/Design/AnimationGraph 25.6절).
namespace rocks::editor {

namespace animation_graph_node_layout_machine {

using ElementResult = Result<SharedPtr<ui::Element>>;

// 조건의 글과 단추 사이다.
constexpr float ButtonGap = 4.0f;

constexpr StringView DisabledPath = "properties.disabled";
constexpr StringView ModePath = "properties.mode";

constexpr StringView TransitionCategory = "Transition";
constexpr StringView BlendCategory = "Blend Settings";
constexpr StringView NotificationsCategory = "Notifications";
constexpr StringView AliasCategory = "State Alias";

constexpr TextLiteral EnabledText = Loc("AnimationGraphEditor.Details.Enabled", "Enabled");
constexpr TextLiteral EnabledToolTip =
    Loc("AnimationGraphEditor.Details.EnabledToolTip",
        "A disabled transition is ignored, as if it were not in the state machine.");
constexpr TextLiteral JunctionText =
    Loc("AnimationGraphEditor.Details.JunctionBlend",
        "The transition out of the junction sets the blend and the notifications.");
constexpr TextLiteral BlendGraphText =
    Loc("AnimationGraphEditor.Details.BlendGraph", "Blend Graph");
constexpr TextLiteral ConditionText = Loc("AnimationGraphEditor.Details.Condition", "Condition");
constexpr TextLiteral EditConditionText =
    Loc("AnimationGraphEditor.Details.EditCondition", "Edit Condition");
constexpr TextLiteral EditConditionToolTip =
    Loc("AnimationGraphEditor.Details.EditConditionToolTip",
        "Opens the graph that decides when this transition can be taken.");
constexpr TextLiteral IgnoredConditionText =
    Loc("AnimationGraphEditor.Details.IgnoredCondition", "The condition graph is ignored");
constexpr TextLiteral TransitionFailedText =
    Loc("AnimationGraphEditor.Details.TransitionFailed", "The transitions could not be changed");

constexpr TextLiteral SelectAllText = Loc("AnimationGraphEditor.Details.SelectAll", "Select All");
constexpr TextLiteral SelectAllToolTip =
    Loc("AnimationGraphEditor.Details.SelectAllToolTip",
        "Selects or clears every state in the list. States added later are not selected. Turn on "
        "All States to include them.");
constexpr TextLiteral NoStatesText =
    Loc("AnimationGraphEditor.Details.NoStates", "This state machine has no states");
constexpr TextLiteral EditAliasTitle =
    Loc("AnimationGraphEditor.Details.EditAliasStates", "Edit State Alias");
constexpr TextLiteral AliasFailedText =
    Loc("AnimationGraphEditor.Details.AliasFailed", "The states of the alias could not be changed");

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

} // namespace animation_graph_node_layout_machine

Result<void> AnimationGraphNodeLayout::AddMachineRows(InspectorLayoutBuilder& layout) noexcept {
    if (plan_.kind == AnimationNodeKind::StateTransition) {
        return AddTransitionRows(layout);
    }

    // 여러 별칭의 상태는 함께 고칠 수 없다.
    const bool isOneAlias =
        plan_.kind == AnimationNodeKind::StateAlias && plan_.readers.Size() == 1;
    return isOneAlias ? AddAliasRows(layout) : Result<void>::Success();
}

// ---- 전이 ----

Result<void> AnimationGraphNodeLayout::AddTransitionRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout_machine;
    // 문서에는 끈 것을 적고 화면에는 켠 것을 보인다.
    InspectorFieldEdit hidden;
    hidden.hidden = true;
    if (auto edited = layout.EditField(DisabledPath, Move(hidden)); !edited) {
        return edited;
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow enabled;
    enabled.tag = "Enabled";
    enabled.field = DisabledPath;
    enabled.name = Text(EnabledText);
    enabled.toolTip = Text(EnabledToolTip);
    enabled.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeEnabledCell(allocator) : NotReady();
    });
    auto done = layout.AddCustomRow(TransitionCategory, Move(enabled));
    if (done) {
        done = plan_.machine.entersJunction ? HideJunctionRows(layout) : AddBlendGraphRow(layout);
    }

    return done && plan_.readers.Size() == 1 ? AddConditionRow(layout) : Move(done);
}

Result<void> AnimationGraphNodeLayout::HideJunctionRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout_machine;
    InspectorFieldEdit hidden;
    hidden.hidden = true;
    auto done = layout.EditField(ModePath, Move(hidden));
    done = done ? layout.HideCategory(BlendCategory) : Move(done);
    done = done ? layout.HideCategory(NotificationsCategory) : Move(done);
    return done ? AddNotice(layout, TransitionCategory, "Junction", JunctionText) : Move(done);
}

Result<void> AnimationGraphNodeLayout::AddBlendGraphRow(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout_machine;
    if (!plan_.isCustomBlend || plan_.readers.Size() != 1) {
        return Result<void>::Success();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = "BlendGraph";
    row.name = Text(BlendGraphText);
    row.afterFields = true;
    row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeBlendGraphButton(allocator) : NotReady();
    });
    return layout.AddCustomRow(TransitionCategory, Move(row));
}

Result<void> AnimationGraphNodeLayout::AddConditionRow(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout_machine;
    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = "Condition";
    row.name = Text(ConditionText);
    row.afterFields = true;
    if (plan_.machine.condition.isAutomatic && plan_.machine.condition.isConnected) {
        row.nameWarning = Text(IgnoredConditionText);
    }

    row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeConditionCell(allocator) : NotReady();
    });
    return layout.AddCustomRow(TransitionCategory, Move(row));
}

Result<void> AnimationGraphNodeLayout::AddNotice(InspectorLayoutBuilder& layout,
                                                 StringView category, StringView tag,
                                                 const TextLiteral& text) noexcept {
    using namespace animation_graph_node_layout_machine;
    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = tag;
    row.name = Text(text);
    row.afterFields = true;
    // 글은 이 파일의 상수라 화면보다 오래 산다.
    row.makeWholeRow = InspectorRowFactory::CreateLambda([weak, shown = &text](
                                                             Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self && self->args_.cells != nullptr
                   ? self->args_.cells->MakeText(allocator, self->rowUi_,
                                                 Delegate<Text()>::CreateLambda(
                                                     [shown]() noexcept { return Text(*shown); }))
                   : NotReady();
    });
    return layout.AddCustomRow(category, Move(row));
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeEnabledCell(Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_graph_node_layout_machine::NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, rowUi_,
        {.read = Delegate<Optional<bool>()>::CreateLambda([weak]() noexcept -> Optional<bool> {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             if (!self || self->plan_.machine.hasEnabled == self->plan_.machine.hasDisabled) {
                 return {};
             }

             return self->plan_.machine.hasEnabled;
         }),
         .mixed = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && self->plan_.machine.hasEnabled && self->plan_.machine.hasDisabled;
         }),
         .write = Delegate<void(bool)>::CreateLambda([weak](bool isEnabled) noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->SetTransitionsEnabled(isEnabled);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeBlendGraphButton(Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_graph_node_layout_machine::NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    return args_.cells->MakeButton(
        allocator, rowUi_,
        {.text = Delegate<Text()>::CreateLambda([]() noexcept {
             return Text(
                 AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction::EditBlendGraph).label);
         }),
         .toolTip = Delegate<Text()>::CreateLambda([]() noexcept {
             return Text(
                 AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction::EditBlendGraph).toolTip);
         }),
         // 이미 있는 그래프는 읽기 전용이어도 볼 수 있다.
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && (!(self->plan_.machine.blendGraph == Guid{}) || self->CanEdit());
         }),
         .run = Delegate<void()>::CreateLambda([weak]() noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->args_.editBlendGraph.ExecuteIfBound();
             }
         })});
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeConditionCell(Allocator& allocator) noexcept {
    using namespace animation_graph_node_layout_machine;
    if (args_.cells == nullptr) {
        return NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    auto text =
        args_.cells->MakeText(allocator, rowUi_, Delegate<Text()>::CreateLambda([weak]() noexcept {
                                  const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                                  return self ? self->plan_.machine.condition.text.Clone() : Text();
                              }));
    auto button = args_.cells->MakeButton(
        allocator, rowUi_,
        {.text = Delegate<Text()>::CreateLambda([]() noexcept { return Text(EditConditionText); }),
         .toolTip =
             Delegate<Text()>::CreateLambda([]() noexcept { return Text(EditConditionToolTip); }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && !(self->plan_.machine.conditionGraph == Guid{});
         }),
         .run = Delegate<void()>::CreateLambda([weak]() noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->args_.openGraph.ExecuteIfBound(self->plan_.machine.conditionGraph);
             }
         })});
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!text || !button || !line) {
        return ElementResult::Failure(!text     ? text.Error()
                                      : !button ? button.Error()
                                                : line.Error());
    }

    auto added = line.Value()->TryAddSlot(text.Value(), ui::Fill(1.0f));
    added =
        added ? line.Value()->TryAddSlot(
                    button.Value(), {.before = ButtonGap, .alignment = ui::StackAlignment::Center})
              : Move(added);
    return added ? ElementResult::Success(SharedPtr<ui::Element>(line.Value()))
                 : ElementResult::Failure(added.Error());
}

void AnimationGraphNodeLayout::SetTransitionsEnabled(bool isEnabled) noexcept {
    using namespace animation_graph_node_layout_machine;
    if (!CanEdit() || plan_.readers.IsEmpty()) {
        return;
    }

    nodegraph::GraphCommandList commands(allocator_);
    const auto build = [&]() noexcept -> Result<void> {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        for (const AnimationNameReader& reader : plan_.readers) {
            if (auto built = BuildAnimationTransitionDisabled(
                    view, args_.nodes->Catalog(), reader.place.graph, {&reader.place.node, 1},
                    !isEnabled, allocator_, commands);
                !built) {
                return built;
            }
        }

        return Result<void>::Success();
    };
    const AnimationGraphNodeAction action = isEnabled ? AnimationGraphNodeAction::EnableTransition
                                                      : AnimationGraphNodeAction::DisableTransition;
    if (RunCommands(build(), commands, AnimationGraphNodeActionInfoOf(action).label,
                    TransitionFailedText)) {
        // 다음 Sync까지 확인란이 옛 값으로 돌아가지 않게 한다.
        plan_.machine.hasEnabled = isEnabled;
        plan_.machine.hasDisabled = !isEnabled;
    }
}

// ---- 별칭 ----

Result<void> AnimationGraphNodeLayout::AddAliasRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_node_layout_machine;
    if (plan_.machine.states.IsEmpty()) {
        return AddNotice(layout, AliasCategory, "NoStates", NoStatesText);
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    InspectorCustomRow all;
    all.tag = "SelectAll";
    all.name = Text(SelectAllText);
    all.toolTip = Text(SelectAllToolTip);
    all.afterFields = true;
    all.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
        return self ? self->MakeAliasCell(Guid{}, allocator) : NotReady();
    });
    if (auto added = layout.AddCustomRow(AliasCategory, Move(all)); !added) {
        return added;
    }

    for (usize index = 0; index < plan_.machine.states.Size(); ++index) {
        const AnimationAliasChoice& choice = plan_.machine.states[index];
        StringBuilder<> tag(allocator_);
        if (auto written = tag.TryAppendFormat("State{}", index); !written) {
            return written;
        }

        InspectorCustomRow row;
        row.tag = tag.View();
        row.name = Text::FromValue(choice.name.View());
        row.afterFields = true;
        row.makeValue = InspectorRowFactory::CreateLambda(
            [weak, state = choice.state](Allocator& allocator) noexcept {
                const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                return self ? self->MakeAliasCell(state, allocator) : NotReady();
            });
        if (auto added = layout.AddCustomRow(AliasCategory, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
AnimationGraphNodeLayout::MakeAliasCell(Guid state, Allocator& allocator) noexcept {
    if (args_.cells == nullptr) {
        return animation_graph_node_layout_machine::NotReady();
    }

    const WeakPtr<AnimationGraphNodeLayout> weak = WeakFromThis();
    return args_.cells->MakeCheck(
        allocator, rowUi_,
        {.read =
             Delegate<Optional<bool>()>::CreateLambda([weak, state]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
                 return self ? self->ReadAliasChoice(state) : Optional<bool>();
             }),
         .mixed = Delegate<bool()>::CreateLambda([weak, state]() noexcept {
             // 상태 하나의 값은 섞이지 않는다. 비었으면 없어진 상태다.
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && state == Guid{} && !self->plan_.machine.states.IsEmpty() &&
                    !self->ReadAliasChoice(state).HasValue();
         }),
         .write = Delegate<void(bool)>::CreateLambda([weak, state](bool isChosen) noexcept {
             if (const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock()) {
                 self->SetAliasStates(state, isChosen);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphNodeLayout> self = weak.Lock();
             return self && self->CanEdit() && !self->plan_.hasAllStates;
         })});
}

Optional<bool> AnimationGraphNodeLayout::ReadAliasChoice(Guid state) const noexcept {
    const bool isAll = state == Guid{};
    Optional<bool> found;
    for (const AnimationAliasChoice& each : plan_.machine.states) {
        if (!isAll && !(each.state == state)) {
            continue;
        }

        if (found && found.Value() != each.isChosen) {
            return {};
        }

        found = each.isChosen;
    }

    return found;
}

void AnimationGraphNodeLayout::SetAliasStates(Guid state, bool isChosen) noexcept {
    using namespace animation_graph_node_layout_machine;
    // 다시 짓기 전의 칸은 앞 계획의 상태를 가리킬 수 있다.
    const bool isAll = state == Guid{};
    if (!CanEdit() || plan_.kind != AnimationNodeKind::StateAlias || plan_.readers.Size() != 1 ||
        (!isAll && !ReadAliasChoice(state).HasValue())) {
        return;
    }

    nodegraph::GraphCommandList commands(allocator_);
    const auto build = [&]() noexcept -> Result<void> {
        Array<Guid> states(allocator_);
        for (const AnimationAliasChoice& each : plan_.machine.states) {
            if (!isAll && !(each.state == state)) {
                continue;
            }

            if (auto added = states.TryPushBack(each.state); !added) {
                return added;
            }
        }

        auto read = args_.model->Read();
        return read ? BuildAnimationAliasStates(read.Value().View(), args_.nodes->Catalog(),
                                                plan_.place.graph, plan_.place.node, states.View(),
                                                isChosen, allocator_, commands)
                    : Result<void>::Failure(read.Error());
    };
    if (!RunCommands(build(), commands, EditAliasTitle, AliasFailedText)) {
        return;
    }

    // 다음 Sync까지 확인란이 옛 값으로 돌아가지 않게 한다.
    for (AnimationAliasChoice& each : plan_.machine.states) {
        if (isAll || each.state == state) {
            each.isChosen = isChosen;
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
