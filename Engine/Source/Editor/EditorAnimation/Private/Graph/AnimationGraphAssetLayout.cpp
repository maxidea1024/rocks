#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphAssetLayout.h"

#include "../Blend/AnimationBlendCells.h"
#include "Members/AnimationGraphMemberNameCell.h"
#include "Members/AnimationGraphMembersView.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationValueType.generated.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_asset_layout {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView SkeletonField = "skeleton";
constexpr StringView ParametersField = "parameters";
constexpr StringView ParameterCategory = "Parameter";

constexpr TextLiteral ParameterText = Loc("AnimationGraphEditor.Details.Parameter", "Parameter");
constexpr TextLiteral NameText = Loc("AnimationGraphEditor.Details.Name", "Name");
constexpr TextLiteral NameToolTip =
    Loc("AnimationGraphEditor.Details.ParameterNameToolTip",
        "The name that game code and calling animation graphs use to set this parameter.");
constexpr TextLiteral TypeText = Loc("AnimationGraphEditor.Details.Type", "Type");
constexpr TextLiteral TypeToolTip =
    Loc("AnimationGraphEditor.Details.TypeToolTip",
        "The type of the value. Changing it disconnects the nodes that read this parameter and "
        "resets the default value.");
constexpr TextLiteral DefaultValueText =
    Loc("AnimationGraphEditor.Details.DefaultValue", "Default Value");

// 벡터의 기본값에서 성분의 필드와 줄 이름이다.
constexpr usize MaxComponents = 3;
constexpr StringView ComponentTags[MaxComponents] = {"X", "Y", "Z"};
constexpr StringView ComponentFields[MaxComponents] = {"x", "y", "z"};

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

// 파라미터 하나의 필드 경로다.
Result<void> WritePath(uint32 index, StringView field, StringBuilder<>& out) noexcept {
    out.Clear();
    return out.TryAppendFormat("{}[{}].{}", ParametersField, index, field);
}

} // namespace animation_graph_asset_layout

AnimationGraphAssetLayout::AnimationGraphAssetLayout(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationGraphAssetLayout::~AnimationGraphAssetLayout() noexcept = default;

InspectorInstanceLayout AnimationGraphAssetLayout::MakeLayout() noexcept {
    return {.type = ObjectTypeIdOf<AnimationGraph>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &AnimationGraphAssetLayout::Customize)};
}

void AnimationGraphAssetLayout::Start(AnimationGraphAssetLayoutArgs&& args) noexcept {
    args_ = Move(args);
}

void AnimationGraphAssetLayout::Release() noexcept {
    args_ = {};
    refresh_ = {};
    shown_ = {};
}

bool AnimationGraphAssetLayout::CanEdit() const noexcept {
    return args_.members && args_.members->CanEdit();
}

uint64 AnimationGraphAssetLayout::Edits() const noexcept {
    const EditorPackageInfo* const package =
        args_.packages != nullptr ? args_.packages->Find(args_.asset) : nullptr;
    return package != nullptr ? package->generation : 0;
}

Optional<AnimationGraphAssetLayout::Shown> AnimationGraphAssetLayout::ReadShown() const noexcept {
    const uint64 key = args_.members ? args_.members->SelectedKey() : NoAnimationGraphMemberKey;
    const AnimationGraphMember* const member =
        args_.members ? args_.members->Model().Find(key) : nullptr;
    if (member == nullptr || member->kind != AnimationGraphMemberKind::Parameter) {
        return Shown{};
    }

    Optional<Shown> shown;
    // 읽지 못하면 비운 채 둔다. 다음 프레임에 다시 읽는다.
    (void)ReadObject<AnimationGraph>(
        args_.packages->Registry(), args_.packages->Access(), args_.object,
        [&](const AnimationGraph& graph) noexcept {
            if (member->index >= graph.parameters.Size()) {
                return Result<void>::Success();
            }

            const AnimationGraphParameter& parameter = graph.parameters[member->index];
            const auto name = args_.names->Acquire(parameter.name);
            const StringView text =
                name && !parameter.name.IsNone() ? name.Value().View() : StringView();
            if (text == member->name.View()) {
                shown = Shown{.member = key, .index = member->index, .type = parameter.type};
            }

            return Result<void>::Success();
        });
    return shown;
}

bool AnimationGraphAssetLayout::NeedsSync() const noexcept {
    const Optional<Shown> shown = args_.members ? ReadShown() : Optional<Shown>();
    return shown && (shownEdits_ != Edits() || shownEditable_ != CanEdit() || !(*shown == shown_));
}

void AnimationGraphAssetLayout::Sync() noexcept {
    if (!NeedsSync()) {
        return;
    }

    const Shown shown = ReadShown().ValueOr(shown_);
    const bool isSame = shown == shown_;
    shown_ = shown;
    shownEdits_ = Edits();
    shownEditable_ = CanEdit();
    if (isSame) {
        args_.cells->Refresh();
    } else {
        refresh_.Request();
    }
}

// ---- 줄 ----

Result<void> AnimationGraphAssetLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_asset_layout;
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    // 목록이 아직 맞지 않으면 에셋을 보이고, 맞은 뒤의 Sync가 다시 짓게 한다.
    shown_ = ReadShown().ValueOr(Shown{});
    shownEdits_ = Edits();
    shownEditable_ = CanEdit();
    auto done = layout.HideField(ParametersField);
    if (!done || shown_.member == NoAnimationGraphMemberKey) {
        return done;
    }

    done = layout.HideField(SkeletonField);
    done = done ? layout.EditCategory(ParameterCategory, InspectorCategoryPriority::Default,
                                      Text(ParameterText))
                : Move(done);
    if (!done) {
        return done;
    }

    // 이름과 타입은 읽는 노드도 함께 고쳐야 하므로 Members의 편집을 쓴다.
    const WeakPtr<AnimationGraphAssetLayout> weak = WeakFromThis();
    InspectorCustomRow name;
    name.tag = "Name";
    name.name = Text(NameText);
    name.toolTip = Text(NameToolTip);
    name.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphAssetLayout> self = weak.Lock();
        return self ? self->MakeNameCell(allocator) : NotReady();
    });
    done = layout.AddCustomRow(ParameterCategory, Move(name));
    if (!done) {
        return done;
    }

    InspectorCustomRow type;
    type.tag = "Type";
    type.name = Text(TypeText);
    type.toolTip = Text(TypeToolTip);
    type.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<AnimationGraphAssetLayout> self = weak.Lock();
        return self ? self->MakeTypeCell(allocator) : NotReady();
    });
    done = layout.AddCustomRow(ParameterCategory, Move(type));
    done = done ? AddDefaultValue(layout) : Move(done);
    return done ? AddFieldRow(layout, "Tooltip", "tooltip", Text()) : Move(done);
}

Result<void> AnimationGraphAssetLayout::AddFieldRow(InspectorLayoutBuilder& layout, StringView tag,
                                                    StringView field, Text&& name) noexcept {
    using namespace animation_graph_asset_layout;
    StringBuilder<> path(allocator_);
    if (auto written = WritePath(shown_.index, field, path); !written) {
        return written;
    }

    InspectorCustomRow row;
    row.tag = tag;
    row.field = path.View();
    row.name = Move(name);
    return layout.AddCustomRow(ParameterCategory, Move(row));
}

Result<void> AnimationGraphAssetLayout::AddDefaultValue(InspectorLayoutBuilder& layout) noexcept {
    using namespace animation_graph_asset_layout;
    StringView field = "defaultValue.x";
    usize components = 0;
    switch (shown_.type) {
    case AnimationValueType::Bool:
        field = "defaultValue.boolValue";
        break;
    case AnimationValueType::Int:
        field = "defaultValue.intValue";
        break;
    case AnimationValueType::Float:
        break;
    case AnimationValueType::Vec2:
        components = 2;
        break;
    case AnimationValueType::Vec3:
        components = 3;
        break;
    case AnimationValueType::Name:
        field = "defaultValue.name";
        break;
    }

    if (components == 0) {
        return AddFieldRow(layout, "DefaultValue", field, Text(DefaultValueText));
    }

    StringBuilder<> paths[MaxComponents] = {
        StringBuilder<>(allocator_), StringBuilder<>(allocator_), StringBuilder<>(allocator_)};
    InspectorCustomRow rows[MaxComponents];
    for (usize index = 0; index < components; ++index) {
        StringBuilder<> component(allocator_);
        auto written = component.TryAppendFormat("defaultValue.{}", ComponentFields[index]);
        written = written ? WritePath(shown_.index, component.View(), paths[index]) : Move(written);
        if (!written) {
            return written;
        }

        rows[index].tag = ComponentTags[index];
        rows[index].field = paths[index].View();
    }

    InspectorCustomGroup group;
    group.tag = "DefaultValue";
    group.name = Text(DefaultValueText);
    group.rows = Span<InspectorCustomRow>(rows, components);
    return layout.AddCustomGroup(ParameterCategory, Move(group));
}

Result<SharedPtr<ui::Element>>
AnimationGraphAssetLayout::MakeNameCell(Allocator& allocator) noexcept {
    return args_.members ? MakeAnimationMemberNameCell(allocator, rowUi_, *args_.cells,
                                                       args_.members, {.key = shown_.member})
                         : animation_graph_asset_layout::NotReady();
}

Result<SharedPtr<ui::Element>>
AnimationGraphAssetLayout::MakeTypeCell(Allocator& allocator) noexcept {
    using namespace animation_graph_asset_layout;
    if (!args_.members) {
        return NotReady();
    }

    // 열거자의 번호가 곧 값이다.
    Array<Text> options(allocator_);
    for (uint32 value = 0; value < AnimationValueTypeCount; ++value) {
        auto name = EnumeratorDisplayName(GeneratedType<AnimationValueType>::Schema(), value);
        if (!name) {
            return ElementResult::Failure(name.Error());
        }

        if (auto added = options.TryPushBack(Move(name.Value())); !added) {
            return ElementResult::Failure(added.Error());
        }
    }

    const WeakPtr<AnimationGraphAssetLayout> weak = WeakFromThis();
    const uint64 key = shown_.member;
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         .read =
             Delegate<Optional<uint32>()>::CreateLambda([weak, key]() noexcept -> Optional<uint32> {
                 // 바꾼 바로 뒤에도 맞게 에셋에서 읽는다.
                 const SharedPtr<AnimationGraphAssetLayout> self = weak.Lock();
                 const Optional<Shown> shown = self ? self->ReadShown() : Optional<Shown>();
                 return shown && shown->member == key
                            ? Optional<uint32>(static_cast<uint32>(shown->type))
                            : Optional<uint32>();
             }),
         .write = Delegate<void(uint32)>::CreateLambda([weak, key](uint32 value) noexcept {
             const SharedPtr<AnimationGraphAssetLayout> self = weak.Lock();
             if (self && self->args_.members) {
                 self->args_.members->CommitType(key, static_cast<AnimationValueType>(value));
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphAssetLayout> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
