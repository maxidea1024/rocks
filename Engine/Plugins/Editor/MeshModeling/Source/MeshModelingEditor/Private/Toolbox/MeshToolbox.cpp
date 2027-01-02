#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshToolbox.h"

#include "../MeshModelingEditorLog.h"
#include "../SkeletalMeshModeling.h"
#include "EditSkinWeightsLayout.h"
#include "MeshToolAssetPanel.h"
#include "MeshToolGroups.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMesh/MeshEditorHost.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr StringView ToolSettingsViewId = "MeshToolSettings";
constexpr TextLiteral SelectToolText =
    Loc("MeshTools.Toolbox.SelectTool", "Select a Tool from the Toolbar");
constexpr TextLiteral ToolsOffText =
    Loc("MeshTools.Toolbox.Off", "The editing tools are off. Turn them on in the toolbar.");

// UE ToolkitStyle.cpp와 ToolkitBuilder.cpp의 여백이다.
constexpr Vec4 TitlePadding{16.0f, 4.0f, 16.0f, 4.0f};
constexpr float NoticeMargin = 5.0f;
constexpr float SettingsMargin = 2.0f;

// 단추 하나짜리 막대를 만든다. 묶음은 세로로 늘어서므로 막대 하나에 하나씩 둔다.
Result<SharedPtr<ui::ToolBar>> MakeBar(Allocator& allocator,
                                       const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                                       ui::VectorImageKey icon, ui::MenuAction&& action,
                                       const Text& toolTip) noexcept {
    ui::ToolBarBuilder builder(allocator, shaper, {}, ui::ToolBarKind::Normal);
    builder.AddButton(name, icon, Move(action), toolTip);
    return builder.MakeToolBar();
}

void RemoveAllChildren(ui::Element& row) noexcept {
    while (row.ChildCount() != 0) {
        if (!row.RemoveChild(*row.ChildAt(row.ChildCount() - 1))) {
            return;
        }
    }
}

} // namespace

MeshToolbox::MeshToolbox(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                         SharedPtr<SkeletalMeshModelingLink> link) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), link_(Move(link)),
      refresh_(*this, Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); })) {
}

MeshToolbox::~MeshToolbox() noexcept {
    Release();
}

Result<void> MeshToolbox::Initialize(const Args& args) noexcept {
    if (!shaper_ || args.editors == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    lease_ = args.lease;
    auto built = BuildParts(args);
    if (built) {
        built = BuildMain();
    }

    if (built) {
        built = BuildRoot();
    }

    if (built) {
        ScheduleRefresh();
    }

    return built;
}

Result<void> MeshToolbox::BuildParts(const Args& args) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto groups = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto main = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto tools = SharedPtr<ui::WrapStack>::TryMake(allocator_, allocator_);
    if (!groups || !main || !tools) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto off = ui::MakePlainLabel(allocator_, shaper_, Text(ToolsOffText), ui::NormalFontSize);
    auto name = ui::MakePlainLabel(allocator_, shaper_, Text(SelectToolText), ui::NormalFontSize);
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    auto settings = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto asset = SharedPtr<MeshToolAssetPanel>::TryMake(allocator_, allocator_, shaper_, link_);
    if (!off || !name || !notice || !settings || !asset) {
        return Result<void>::Failure(!off        ? off.Error()
                                     : !name     ? name.Error()
                                     : !notice   ? notice.Error()
                                     : !settings ? settings.Error()
                                                 : asset.Error());
    }

    auto skinWeights = UniquePtr<EditSkinWeightsLayout>::TryMake(allocator_, allocator_, link_);
    if (!skinWeights) {
        return Result<void>::Failure(skinWeights.Error());
    }

    skinWeights_ = Move(skinWeights.Value());
    layouts_[0] = {.type = TypeIdOf<EditSkinWeightsToolSettings>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       skinWeights_.Get(), &EditSkinWeightsLayout::Customize)};
    groups_ = Move(groups.Value());
    main_ = Move(main.Value());
    tools_ = Move(tools.Value());
    tools_->SetUseAllottedSize(true);
    off_ = Move(off.Value());
    toolName_ = Move(name.Value());
    notice_ = Move(notice.Value());
    settings_ = Move(settings.Value());
    assetPanel_ = Move(asset.Value());
    auto built = notice_->Initialize({.kind = ui::NoticeKind::Info});
    if (built) {
        built = settings_->Initialize({.editors = args.editors,
                                       .viewId = ToolSettingsViewId,
                                       .layouts = args.layouts,
                                       .instanceLayouts = layouts_,
                                       .emptyText = SelectToolText});
    }

    return built ? assetPanel_->Initialize() : Move(built);
}

Result<void> MeshToolbox::BuildMain() noexcept {
    auto title = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto built = title.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Header));
    if (built) {
        built = title.Value()->SetPadding(TitlePadding);
    }

    if (built) {
        built = title.Value()->TryAddChild(toolName_);
    }

    if (!built) {
        return built;
    }

    titleBar_ = SharedPtr<ui::Element>(title.Value());
    built = main_->TryAddSlot(tools_, {});
    if (built) {
        built = main_->TryAddSlot(titleBar_, {});
    }

    if (built) {
        built = main_->TryAddSlot(notice_, {.before = NoticeMargin,
                                            .after = NoticeMargin,
                                            .crossBefore = NoticeMargin,
                                            .crossAfter = NoticeMargin});
    }

    if (built) {
        built = main_->TryAddSlot(
            settings_,
            {.rule = ui::StackSizeRule::Fill, .before = SettingsMargin, .after = SettingsMargin});
    }

    return built ? main_->TryAddSlot(assetPanel_, {}) : Move(built);
}

Result<void> MeshToolbox::BuildRoot() noexcept {
    auto root = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto built = root.Value()->TryAddSlot(groups_, {});
    if (built) {
        built = root.Value()->TryAddSlot(main_, {.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = root.Value()->TryAddSlot(off_, {.rule = ui::StackSizeRule::Fill,
                                                .before = TitlePadding.x,
                                                .after = TitlePadding.z,
                                                .crossBefore = TitlePadding.x});
    }

    if (built) {
        built = TryAddChild(root.Value());
    }

    if (built) {
        root_ = Move(root.Value());
        off_->SetVisibility(ui::Visibility::Collapsed);
    }

    return built;
}

void MeshToolbox::Release() noexcept {
    refresh_.Stop();
    if (settings_) {
        (void)settings_->SetTargets({});
    }

    if (assetPanel_) {
        assetPanel_->Release();
    }

    DropTools();
    SetEnabled(false);
}

void MeshToolbox::OnGroupChanged() noexcept {
    buttonsStale_ = true;
    ScheduleRefresh();
}

void MeshToolbox::OnToolActiveChanged(bool active) noexcept {
    if (!active) {
        // 도구의 설정 객체는 이미 없다.
        (void)ShowSettings({});
    }

    assetPanel_->SetExpanded(!active);
}

void MeshToolbox::DropTools() noexcept {
    buttonsStale_ = true;
    if (groups_) {
        RemoveAllChildren(*groups_);
    }

    if (tools_) {
        RemoveAllChildren(*tools_);
    }
}

void MeshToolbox::SettleSettings(bool keeps) noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (keeps && app != nullptr && app->IsFocusWithin(*settings_)) {
        // 쓰던 글은 초점을 잃을 때 확정된다.
        (void)app->SetFocus(0, SharedPtr<ui::Element>{});
    }

    if (keeps && !settings_->IsDragging()) {
        return;
    }

    // 대상을 비우면 끌던 값이 시작 값으로 돌아간다. 도구가 계속 켜져 있으면 다시 보인다.
    (void)ShowSettings({});
    ScheduleRefresh();
}

Result<void> MeshToolbox::AddGroup(StringView group) noexcept {
    const MeshToolGroupLook look = LookOfMeshToolGroup(group);
    auto bar =
        MakeBar(allocator_, shaper_, look.name, look.icon,
                {.execute = Delegate<void()>::CreateLambda([link = link_, group]() noexcept {
                     if (link->modeling != nullptr) {
                         link->modeling->SelectGroup(group);
                     }
                 }),
                 .isChecked = Delegate<bool()>::CreateLambda([link = link_, group]() noexcept {
                     return link->modeling != nullptr && link->modeling->Group() == group;
                 }),
                 .check = ui::MenuCheckKind::Radio},
                look.toolTip);
    return bar ? groups_->TryAddSlot(bar.Value(), {}) : Result<void>::Failure(bar.Error());
}

Result<void> MeshToolbox::AddTools(StringView group) noexcept {
    const MeshToolRegistry& registry = link_->modeling->Editing().Session().Registry();
    for (usize index = 0; index < registry.Count(); ++index) {
        const MeshToolItem tool = registry.At(index);
        if (tool.group != group) {
            continue;
        }

        auto bar = MakeBar(
            allocator_, shaper_, *tool.displayName, tool.icon,
            {.execute = Delegate<void()>::CreateLambda([link = link_, id = tool.id]() noexcept {
                 if (link->modeling != nullptr) {
                     link->modeling->StartTool(id);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([link = link_, id = tool.id]() noexcept {
                 return link->modeling != nullptr && link->modeling->CanStartTool(id);
             }),
             .isChecked = Delegate<bool()>::CreateLambda([link = link_, id = tool.id]() noexcept {
                 return link->modeling != nullptr &&
                        link->modeling->Editing().Session().ActiveId() == id;
             }),
             .check = ui::MenuCheckKind::Radio},
            *tool.toolTip);
        if (!bar) {
            return Result<void>::Failure(bar.Error());
        }

        if (auto added = tools_->TryAddSlot(bar.Value(), {.shrinksToLine = true}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MeshToolbox::RebuildButtons() noexcept {
    DropTools();
    Array<StringView> groups(allocator_);
    const MeshToolRegistry& registry = link_->modeling->Editing().Session().Registry();
    auto built = CollectMeshToolGroups(registry, groups);
    if (!built || groups.IsEmpty()) {
        buttonsStale_ = !built;
        return built;
    }

    // 고른 묶음에 도구가 없으면 첫 묶음을 보인다.
    StringView shown = groups[0];
    for (const StringView group : groups) {
        if (group == link_->modeling->Group()) {
            shown = group;
        }
    }

    if (shown != link_->modeling->Group()) {
        link_->modeling->SelectGroup(shown);
    }

    for (const StringView group : groups) {
        if (built) {
            built = AddGroup(group);
        }
    }

    if (built) {
        built = AddTools(shown);
    }

    buttonsStale_ = !built;
    return built;
}

void MeshToolbox::Refresh() noexcept {
    if (link_->modeling == nullptr) {
        return;
    }

    const bool isOn = link_->modeling->Editing().IsEnabled();
    groups_->SetVisibility(isOn ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    main_->SetVisibility(isOn ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    off_->SetVisibility(isOn ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    auto shown = isOn && buttonsStale_ ? RebuildButtons() : Result<void>::Success();
    if (shown) {
        shown = ShowTool();
    }

    if (shown) {
        shown = ShowSettings(link_->modeling->Editing().Session().Settings());
    }

    if (shown) {
        shown = assetPanel_->Refresh();
    }

    if (!shown) {
        Log::Warning(LogMeshModelingEditor, "The Toolbox could not be updated ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> MeshToolbox::ShowTool() noexcept {
    const SkeletalMeshEditing& editing = link_->modeling->Editing();
    const MeshToolSession& session = editing.Session();
    const MeshToolRegistry& registry = session.Registry();
    titleBar_->SetVisibility(session.IsActive() ? ui::Visibility::Visible
                                                : ui::Visibility::Collapsed);
    for (usize index = 0; index < registry.Count(); ++index) {
        const MeshToolItem tool = registry.At(index);
        if (session.IsActive() && tool.id == session.ActiveId()) {
            if (auto named =
                    ui::BindPlainLabel(*toolName_, shaper_, *tool.displayName, ui::NormalFontSize);
                !named) {
                return named;
            }
        }
    }

    const Text& notice = editing.Notice();
    const bool hasNotice = session.IsActive() && !notice.IsEmpty();
    notice_->SetVisibility(hasNotice ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return hasNotice ? notice_->SetMessage(notice) : Result<void>::Success();
}

Result<void> MeshToolbox::ShowSettings(ObjectHandle settings) noexcept {
    if (settings == shownSettings_) {
        skinWeights_->Follow();
        return Result<void>::Success();
    }

    shownSettings_ = {};
    if (settings.IsNull()) {
        return settings_->SetTargets({});
    }

    MeshEditorHost& host = link_->modeling->Host();
    const ObjectHandle objects[] = {settings};
    auto shown = settings_->SetTargets(
        {.document = &host.Document(), .commands = &host.Commands(), .objects = objects});
    if (shown) {
        shownSettings_ = settings;
    }

    return shown;
}

Vec2 MeshToolbox::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return root_ ? root_->SlotDesiredSize() : Vec2{};
}

Result<void> MeshToolbox::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    refresh_.OnArranged();
    return root_ ? root_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                 : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
