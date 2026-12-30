#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParametersTab.h"

#include "../EditorMaterialLog.h"
#include "../Instances/MaterialInstanceCreation.h"
#include "../Instances/MaterialInstanceSaving.h"
#include "MaterialCalledParameterList.h"
#include "MaterialParameterGroupHandle.h"
#include "MaterialParameterGroupMove.h"
#include "MaterialParameterList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Parameters/StaticComponentMaskParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticComponentMaskParameterProperties.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 머티리얼 편집기의 Parameters 탭이다(Docs/Design/MaterialEditor 13.5절 MED72).
namespace rocks::editor {

namespace {

using material::StaticComponentMaskParameterProperties;

constexpr TextLiteral ParametersEmptyText =
    Loc("MaterialEditor.Parameters.Empty", "Add a parameter to the graph to see it here.");
// 묶음 이름이 없는 파라미터의 분류다(UE "Global").
constexpr TextLiteral ParametersGlobalText = Loc("MaterialEditor.Parameters.Global", "Global");
// 이름을 적지 않은 파라미터다.
constexpr TextLiteral ParametersUnnamedText = Loc("MaterialEditor.Parameters.Unnamed", "None");
constexpr TextLiteral ParametersFoundInText =
    Loc("MaterialEditor.Parameters.FoundIn", "Found in: {Path}");
constexpr TextLiteral ParametersDescribedText =
    Loc("MaterialEditor.Parameters.Described", "{Description}\nFound in: {Path}");
constexpr TextLiteral ParametersPageText =
    Loc("MaterialEditor.Parameters.FontPage", "{Name} Page",
        {.note = "The page of the font a font parameter shows"});

constexpr TextLiteral ParametersSaveChildText =
    Loc("MaterialEditor.Parameters.SaveChild", "Save Child");
constexpr TextLiteral ParametersSaveChildToolTip =
    Loc("MaterialEditor.Parameters.SaveChildToolTip", "Save To Child Instance");

// 단추 둘레의 여백이다(UE 2).
constexpr float ParametersButtonPadding = 2.0f;
// 고칠 수 있는 줄과 함수 안의 파라미터가 나눠 갖는 높이다.
constexpr float ParametersRowsShare = 2.0f;
constexpr float ParametersCalledShare = 1.0f;

// undo 이름이다.
constexpr StringView ParametersMaskTitle = "Edit Static Component Mask";
constexpr StringView ParametersResetTitle = "Reset to Default";
constexpr StringView ParametersMoveGroupTitle = "Reorder Parameter Groups";

constexpr StringView ParametersGroupOrderField = "parameterGroups";

constexpr StringView ParametersNodeProperties = "properties";
constexpr StringView ParametersNodeDescription = "description";
constexpr StringView ParametersFontPageField = "fontTexturePage";
// 글꼴 페이지 줄의 이름 끝이다(노드 id와 가른다).
constexpr StringView ParametersFontPageTag = ".Page";

constexpr usize ParametersMaskChannelCount = 4;
constexpr StringView ParametersMaskNames[ParametersMaskChannelCount] = {"R", "G", "B", "A"};
constexpr StringView ParametersMaskPaths[ParametersMaskChannelCount] = {
    "properties.defaultR", "properties.defaultG", "properties.defaultB", "properties.defaultA"};
constexpr bool StaticComponentMaskParameterProperties::* ParametersMaskFields[] = {
    &StaticComponentMaskParameterProperties::defaultR,
    &StaticComponentMaskParameterProperties::defaultG,
    &StaticComponentMaskParameterProperties::defaultB,
    &StaticComponentMaskParameterProperties::defaultA};
// 체크 사이의 간격이다.
constexpr float ParametersMaskGap = 8.0f;

// 줄의 이름이나 필드 경로를 담는 길이다(넘치면 할당한다).
constexpr usize ParametersPathBytes = 96;

Text ParameterRowName(const MaterialParameterRow& row) noexcept {
    return row.name.IsEmpty() ? Text(ParametersUnnamedText) : Text::FromValue(row.name.View());
}

Text ParameterRowToolTip(const MaterialParameterRow& row, StringView path) noexcept {
    if (row.description.IsEmpty()) {
        return Text::Format(Text(ParametersFoundInText), {{"Path", Text::FromValue(path)}});
    }

    return Text::Format(Text(ParametersDescribedText),
                        {{"Description", Text::FromValue(row.description.View())},
                         {"Path", Text::FromValue(path)}});
}

} // namespace

MaterialParametersTab::MaterialParametersTab(Allocator& allocator) noexcept
    : allocator_(allocator), rows_(allocator) {
}

MaterialParametersTab::~MaterialParametersTab() noexcept {
    Stop();
}

Result<void> MaterialParametersTab::Start(MaterialParametersTabArgs&& args) noexcept {
    if (nodes_ || args.graphs == nullptr || args.graphCommands == nullptr ||
        args.catalog == nullptr || !args.model || !args.makeDetails.IsBound() ||
        args.details.document == nullptr || args.details.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto nodes = UniquePtr<GraphNodeEditing>::TryMake(allocator_, allocator_, *args.graphs,
                                                      *args.graphCommands);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto started = nodes.Value()->Start(args.details.document->Id(), args.details.object);
        !started) {
        return started;
    }

    nodes.Value()->SetOnPropertyChange(Move(args.adjust));
    nodes.Value()->SetOnRejected(Move(args.rejected));
    nodes.Value()->SetSuggestions(args.suggestions);
    // 내용이 이 객체보다 오래 살 수 있어 배치도 약하게 잡는다.
    layouts_[0] = {.type = ObjectTypeIdOf<GraphNodeObject>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateLambda(
                       [weak = WeakFromThis()](InspectorLayoutBuilder& layout) noexcept {
                           const SharedPtr<MaterialParametersTab> tab = weak.Lock();
                           return tab ? tab->BuildLayout(layout) : Result<void>::Success();
                       })};
    AssetDetailsArgs details = args.details;
    details.object = {};
    details.instanceLayouts = Span<const InspectorInstanceLayout>(layouts_, 1);
    details.emptyText = ParametersEmptyText;
    auto content = args.makeDetails.Execute(details);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    if (!content.Value().retarget.IsBound()) {
        if (content.Value().release.IsBound()) {
            content.Value().release.Execute();
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    content_ = Move(content.Value());
    nodes_ = Move(nodes.Value());
    args_ = Move(args);
    listedRevision_ = 0;
    calledRevision_ = 0;
    if (auto made = MakePanel(content_.element); !made) {
        Stop();
        return made;
    }

    ShowParts();
    return Result<void>::Success();
}

SharedPtr<ui::Element> MaterialParametersTab::Element() const noexcept {
    return SharedPtr<ui::Element>(panel_);
}

Result<void> MaterialParametersTab::MakePanel(const SharedPtr<ui::Element>& rows) noexcept {
    auto panel =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto save = MakeSaveRow();
    if (!panel || !save) {
        return Result<void>::Failure(!panel ? panel.Error() : save.Error());
    }

    Result<void> added = panel.Value()->TryAddSlot(save.Value(), ui::Auto);
    if (added) {
        added = panel.Value()->TryAddSlot(rows, ui::Fill(ParametersRowsShare));
    }

    if (added && args_.called) {
        auto list = SharedPtr<MaterialCalledParameterList>::TryMake(allocator_, allocator_,
                                                                    args_.details.shaper);
        added = list ? list.Value()->Initialize() : Result<void>::Failure(list.Error());
        if (added) {
            added = panel.Value()->TryAddSlot(SharedPtr<ui::Element>(list.Value()),
                                              ui::Fill(ParametersCalledShare));
        }

        if (added) {
            calledList_ = Move(list.Value());
            // 표는 이 객체보다 오래 살 수 있다.
            calledList_->SetOnOpened(MaterialCalledParameterList::OpenedHandler::CreateLambda(
                [weak = WeakFromThis()](const MaterialCalledParameter& parameter) noexcept {
                    if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
                        tab->args_.openCalled.ExecuteIfBound(parameter.function, parameter.node);
                    }
                }));
        }
    }

    if (added) {
        saveRow_ = Move(save.Value());
        panel_ = Move(panel.Value());
    }

    return added;
}

Result<SharedPtr<ui::Element>> MaterialParametersTab::MakeSaveRow() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SharedPtr<ui::TextShaper>& shaper = args_.details.shaper;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto blank =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper);
    if (!row || !blank || !button) {
        return ElementResult::Failure(!row ? row.Error() : !blank ? blank.Error() : button.Error());
    }

    Result<void> made = button.Value()->Initialize(
        {.text = Text(ParametersSaveChildText),
         .onClicked = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
             if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
                 tab->SaveChild();
             }
         })});
    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator_, shaper,
                                  Text(ParametersSaveChildToolTip));
    }

    button.Value()->SetEnabled(args_.details.assets != nullptr &&
                               args_.details.browsing != nullptr);
    // 단추는 오른쪽 끝에 놓는다.
    if (made) {
        made = row.Value()->TryAddSlot(SharedPtr<ui::Element>(blank.Value()), ui::Fill(1.0f));
    }

    if (made) {
        made = row.Value()->TryAddSlot(SharedPtr<ui::Element>(button.Value()), ui::Auto);
    }

    if (made) {
        made = row.Value()->SetSlotPadding(*button.Value(), ParametersButtonPadding);
    }

    return made ? ElementResult::Success(SharedPtr<ui::Element>(row.Value()))
                : ElementResult::Failure(made.Error());
}

void MaterialParametersTab::ShowParts() noexcept {
    const bool hasCalled = calledList_ && !calledList_->Parameters().IsEmpty();
    saveRow_->SetVisibility(hasCalled || !rows_.IsEmpty() ? ui::Visibility::Visible
                                                          : ui::Visibility::Collapsed);
    if (calledList_) {
        calledList_->SetVisibility(hasCalled ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    }
}

void MaterialParametersTab::SaveChild() noexcept {
    if (!nodes_ || !panel_) {
        return;
    }

    const auto saving = [](const MaterialParametersTabArgs& args) noexcept {
        return MaterialInstanceSaving{.assets = args.details.assets,
                                      .browsing = args.details.browsing,
                                      .window = args.window};
    };
    // 실패는 AskMaterialInstancePath가 알린다.
    (void)AskMaterialInstancePath(
        allocator_, saving(args_), *panel_, args_.asset,
        MaterialInstanceSaveFailedText(args_.isFunction),
        PathDialogCallback::CreateLambda([weak = WeakFromThis(), saving](StringView path) noexcept {
            const SharedPtr<MaterialParametersTab> tab = weak.Lock();
            if (!tab || !tab->nodes_) {
                return;
            }

            const MaterialParametersTabArgs& args = tab->args_;
            ShowMaterialInstanceSaved(tab->allocator_, saving(args),
                                      SaveNewMaterialInstance(tab->allocator_, *args.details.assets,
                                                              {.path = path, .parent = args.asset}),
                                      path, MaterialInstanceSaveFailedText(args.isFunction));
        }));
}

void MaterialParametersTab::Stop() noexcept {
    if (!nodes_) {
        return;
    }

    // Inspector가 열린 편집을 닫으며 알림을 내지 않게 한다.
    nodes_->SetOnRejected({});
    content_.retarget = {};
    if (content_.release.IsBound()) {
        Delegate<void()> release = Move(content_.release);
        release.Execute();
    }

    if (calledList_) {
        calledList_->SetOnOpened({});
    }

    nodes_ = nullptr;
    rows_.Clear();
    ordersGroups_ = false;
    args_.called = nullptr;
    args_.openCalled = {};
    args_.window = nullptr;
    args_.model.Reset();
    args_.canvas = {};
    args_.readPath = {};
    args_.graphs = nullptr;
    args_.graphCommands = nullptr;
}

void MaterialParametersTab::Update(bool canRead, bool isShown) noexcept {
    if (!nodes_ || !isShown) {
        return;
    }

    const uint64 revision = args_.details.document->Revision();
    if (canRead && revision != listedRevision_) {
        const Result<void> refreshed = Refresh();
        // Busy면 다음 프레임에 다시 한다.
        if (refreshed || refreshed.Error() != ErrorCode::Busy) {
            listedRevision_ = revision;
        }

        if (!refreshed && refreshed.Error() != ErrorCode::Busy) {
            Log::Error(LogEditorMaterial, "The material parameters could not be listed ({Error})",
                       ErrorCodeName(refreshed.Error()));
        }
    }

    UpdateCalled(canRead);
    if (nodes_->HasPending()) {
        nodes_->Flush();
    }
}

bool MaterialParametersTab::NeedsCalled() const noexcept {
    return calledList_ && args_.called &&
           (args_.details.document->Revision() != calledRevision_ || args_.called->HasChanges());
}

void MaterialParametersTab::UpdateCalled(bool canRead) noexcept {
    if (canRead && NeedsCalled()) {
        const uint64 revision = args_.details.document->Revision();
        const Result<void> refreshed = RefreshCalled();
        // Busy면 다음 프레임에 다시 한다.
        if (refreshed || refreshed.Error() != ErrorCode::Busy) {
            calledRevision_ = revision;
        }

        if (!refreshed && refreshed.Error() != ErrorCode::Busy) {
            // 문서나 에셋이 바뀔 때까지 다시 하지 않는다.
            args_.called->NoteFailed();
            Log::Error(LogEditorMaterial,
                       "The parameters of the called material functions could not be listed "
                       "({Error})",
                       ErrorCodeName(refreshed.Error()));
        }
    }

    ShowParts();
}

Result<void> MaterialParametersTab::RefreshCalled() noexcept {
    Array<MaterialCalledParameter> parameters(allocator_);
    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (auto collected = args_.called->Collect(read.Value().View(), parameters); !collected) {
        return collected;
    }

    // 같은 줄이면 고른 줄과 스크롤을 지킨다.
    if (!SameMaterialCalledParameters(parameters.View(), calledList_->Parameters())) {
        calledList_->SetParameters(Move(parameters));
    }

    return Result<void>::Success();
}

bool MaterialParametersTab::NeedsFrames(bool canRead, bool isShown) const noexcept {
    return nodes_ && isShown &&
           ((canRead && (args_.details.document->Revision() != listedRevision_ || NeedsCalled())) ||
            nodes_->HasPending());
}

Result<void> MaterialParametersTab::Refresh() noexcept {
    Array<MaterialParameterRow> rows(allocator_);
    {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // 함수에는 묶음의 차례가 없다.
        ObjectRegistry& objects = args_.details.document->History().Registry();
        auto material = objects.Resolve<Material>(objects.OwnerAccess(), args_.details.object);
        Span<const String> groupOrder{};
        ordersGroups_ = material.IsOk();
        if (material) {
            auto value = material.Value().Get();
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            groupOrder = value.Value()->parameterGroups.View();
        }

        if (auto listed =
                ListMaterialParameters(allocator_, read.Value().View(), read.Value().Layout(),
                                       *args_.catalog, groupOrder, rows);
            !listed) {
            return listed;
        }
    }

    if (SameMaterialParameterRows(rows.View(), rows_.View())) {
        return Result<void>::Success();
    }

    return ShowRows(Move(rows));
}

Result<void> MaterialParametersTab::ShowRows(Array<MaterialParameterRow>&& rows) noexcept {
    Array<GraphNodePlace> places(allocator_);
    for (const MaterialParameterRow& row : rows) {
        if (auto added = places.TryPushBack(row.place); !added) {
            return added;
        }
    }

    if (places.IsEmpty()) {
        // Inspector가 손을 뗀 뒤 대리 객체를 놓는다.
        if (auto emptied = content_.retarget.Execute({}); !emptied) {
            return emptied;
        }

        rows_.Clear();
        return nodes_->ShowNodes({});
    }

    if (auto shown = nodes_->ShowNodes(places.View()); !shown) {
        return shown;
    }

    // 여기부터는 앞의 대리 객체가 없다. 줄과 대상이 어긋나면 줄을 비운다.
    rows_ = Move(rows);
    const Span<const ObjectHandle> targets = nodes_->Targets();
    Result<void> shown = targets.Size() == rows_.Size()
                             ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::NotFound);
    if (shown) {
        // 보기의 대상은 배치를 부를 객체 하나다. 줄마다 제 객체를 보인다.
        shown = content_.retarget.Execute({.document = &nodes_->Document(),
                                           .commands = &nodes_->Commands(),
                                           .objects = targets.Left(1),
                                           .defaults = nodes_.Get()});
    }

    if (!shown) {
        rows_.Clear();
        (void)content_.retarget.Execute({});
    }

    return shown;
}

Result<void> MaterialParametersTab::BuildLayout(InspectorLayoutBuilder& layout) noexcept {
    Result<void> built = layout.HideField(ParametersNodeProperties);
    if (built) {
        built = layout.HideField(ParametersNodeDescription);
    }

    String path(allocator_);
    if (built && args_.readPath.IsBound()) {
        // 경로를 모르면 툴팁에서만 빠진다.
        if (auto read = args_.readPath.Execute(path); !read) {
            Log::Warning(LogEditorMaterial, "The path of the material is not known ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    StringBuilder<ParametersPathBytes> category(allocator_);
    for (usize index = 0; built && index < rows_.Size(); ++index) {
        const MaterialParameterRow& row = rows_[index];
        if (index == 0 ||
            !SameMaterialParameterGroup(row.group.View(), rows_[index - 1].group.View())) {
            category.Clear();
            built = AppendMaterialParameterCategory(category, args_.asset, row.group.View());
            if (built) {
                built =
                    layout.EditCategory(category.View(), InspectorCategoryPriority::Default,
                                        row.group.IsEmpty() ? Text(ParametersGlobalText)
                                                            : Text::FromValue(row.group.View()));
            }

            if (built) {
                built = AddGroupHandle(layout, category.View(), index);
            }
        }

        if (built) {
            built = AddRow(layout, category.View(), index, path.View());
        }

        if (!built && built.Error() == ErrorCode::CapacityExceeded) {
            // 앞의 줄은 그대로 고칠 수 있다.
            Log::Warning(LogEditorMaterial,
                         "The Parameters tab shows the first {Shown} of {Count} parameters", index,
                         rows_.Size());
            return Result<void>::Success();
        }
    }

    return built;
}

Result<void> MaterialParametersTab::ShownGroups(Array<StringView>& out) const noexcept {
    for (const MaterialParameterRow& row : rows_) {
        const bool isShown =
            !out.IsEmpty() && SameMaterialParameterGroup(out[out.Size() - 1], row.group.View());
        if (row.group.IsEmpty() || isShown) {
            continue;
        }

        if (auto added = out.TryPushBack(row.group.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialParametersTab::AddGroupHandle(InspectorLayoutBuilder& layout,
                                                   StringView category, usize index) noexcept {
    // 이름 없는 묶음은 늘 맨 앞이다. 하나뿐인 묶음은 옮길 곳이 없다.
    Array<StringView> groups(allocator_);
    if (auto listed = ShownGroups(groups); !listed) {
        return listed;
    }

    if (!ordersGroups_ || rows_[index].group.IsEmpty() || groups.Size() < 2) {
        return Result<void>::Success();
    }

    return layout.SetCategoryHeader(
        category, InspectorRowFactory::CreateLambda(
                      [weak = WeakFromThis(), index](Allocator& allocator) noexcept {
                          const SharedPtr<MaterialParametersTab> tab = weak.Lock();
                          return tab ? tab->MakeGroupHandle(allocator, index)
                                     : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                      }));
}

Result<SharedPtr<ui::Element>> MaterialParametersTab::MakeGroupHandle(Allocator& allocator,
                                                                      usize index) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (index >= rows_.Size()) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    String target(allocator);
    if (auto named = target.TryAssign(rows_[index].group.View()); !named) {
        return ElementResult::Failure(named.Error());
    }

    MaterialParameterGroupHandleArgs args;
    args.tab = this;
    args.group = rows_[index].group.View();
    args.shaper = args_.details.shaper;
    args.isReadOnly = Delegate<bool()>::CreateLambda([weak = WeakFromThis()]() noexcept {
        const SharedPtr<MaterialParametersTab> tab = weak.Lock();
        return !tab || tab->IsReadOnly();
    });
    auto drop = Delegate<void(StringView, bool)>::TryCreateLambda(
        allocator,
        [weak = WeakFromThis(), target = Move(target)](StringView moved, bool isAbove) noexcept {
            const SharedPtr<MaterialParametersTab> tab = weak.Lock();
            const Result<void> done =
                tab ? tab->MoveGroup(moved, target.View(), isAbove) : Result<void>::Success();
            if (!done) {
                Log::Warning(LogEditorMaterial, "The parameter group could not be moved ({Error})",
                             ErrorCodeName(done.Error()));
            }
        });
    if (!drop) {
        return ElementResult::Failure(drop.Error());
    }

    args.drop = Move(drop.Value());
    auto handle = MaterialParameterGroupHandle::Make(allocator, Move(args));
    return handle ? ElementResult::Success(SharedPtr<ui::Element>(handle.Value()))
                  : ElementResult::Failure(handle.Error());
}

Result<void> MaterialParametersTab::MoveGroup(StringView moved, StringView target,
                                              bool isAbove) noexcept {
    if (!nodes_ || IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (!ordersGroups_) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<StringView> shown(allocator_);
    if (auto listed = ShownGroups(shown); !listed) {
        return listed;
    }

    EditDocument& document = *args_.details.document;
    ObjectRegistry& objects = document.History().Registry();
    const ObjectHandle material = args_.details.object;
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(objects, objects.OwnerAccess(), material,
                                        ParametersGroupOrderField, path);
        !parsed) {
        return parsed;
    }

    const auto apply = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
            auto lease = objects.ResolveForWrite<Material>(objects.OwnerAccess(), object);
            auto value = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
            return value ? MoveMaterialParameterGroup(shown.View(), moved, target, isAbove,
                                                      value.Value()->parameterGroups)
                         : Result<bool>::Failure(value.Error());
        });
    CommandHeader header;
    header.document = document.Id();
    header.expectedRevision = AnyRevision;
    const Guid fields[] = {path.View().steps[0].fieldId};
    const CommandResult result = args_.details.commands->EditFields(
        header, Span<const ObjectHandle>(&material, 1), fields, apply, ParametersMoveGroupTitle);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

Result<void> MaterialParametersTab::AddRow(InspectorLayoutBuilder& layout, StringView category,
                                           usize index, StringView path) noexcept {
    const material::MaterialNodeDefinition& definition = *rows_[index].definition;
    const StringView field = MaterialParameterValueField(definition);
    if (field.IsEmpty()) {
        return AddMaskRow(layout, category, index, path);
    }

    if (auto added = AddFieldRow(layout, category, index, path, field, false); !added) {
        return added;
    }

    return HasMaterialNodeField(definition.propertiesSchema(), ParametersFontPageField)
               ? AddFieldRow(layout, category, index, path, ParametersFontPageField, true)
               : Result<void>::Success();
}

Result<void> MaterialParametersTab::AddFieldRow(InspectorLayoutBuilder& layout, StringView category,
                                                usize index, StringView path, StringView field,
                                                bool isPage) noexcept {
    const MaterialParameterRow& data = rows_[index];
    StringBuilder<ParametersPathBytes> tag(allocator_);
    StringBuilder<ParametersPathBytes> value(allocator_);
    Result<void> built = tag.TryAppendFormat("{}", data.place.node);
    if (built && isPage) {
        built = tag.TryAppend(ParametersFontPageTag);
    }

    if (built) {
        built = value.TryAppendFormat("{}.{}", ParametersNodeProperties, field);
    }

    if (!built) {
        return built;
    }

    const ObjectHandle objects[] = {Target(index)};
    InspectorCustomRow row;
    row.tag = tag.View();
    row.field = value.View();
    row.objects = objects;
    row.name = isPage ? Text::Format(Text(ParametersPageText), {{"Name", ParameterRowName(data)}})
                      : ParameterRowName(data);
    row.filterText = row.name.Clone();
    row.toolTip = ParameterRowToolTip(data, path);
    row.onDoubleClicked = Delegate<void()>::CreateLambda([weak = WeakFromThis(), index]() noexcept {
        if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
            tab->JumpTo(index);
        }
    });
    return layout.AddCustomRow(category, Move(row));
}

Result<void> MaterialParametersTab::AddMaskRow(InspectorLayoutBuilder& layout, StringView category,
                                               usize index, StringView path) noexcept {
    const MaterialParameterRow& data = rows_[index];
    StringBuilder<ParametersPathBytes> tag(allocator_);
    if (auto built = tag.TryAppendFormat("{}", data.place.node); !built) {
        return built;
    }

    const WeakPtr<MaterialParametersTab> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = tag.View();
    row.name = ParameterRowName(data);
    row.filterText = row.name.Clone();
    row.toolTip = ParameterRowToolTip(data, path);
    row.makeValue = InspectorRowFactory::CreateLambda([weak, index](Allocator& allocator) noexcept {
        const SharedPtr<MaterialParametersTab> tab = weak.Lock();
        return tab ? tab->MakeMaskCell(allocator, index)
                   : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MaterialParametersTab> tab = weak.Lock();
        return tab && !tab->IsReadOnly();
    });
    row.reset = Delegate<void()>::CreateLambda([weak, index]() noexcept {
        if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
            tab->ResetMask(index);
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, index]() noexcept {
        const SharedPtr<MaterialParametersTab> tab = weak.Lock();
        return tab && tab->AnyMaskDiffers(index);
    });
    row.onDoubleClicked = Delegate<void()>::CreateLambda([weak, index]() noexcept {
        if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
            tab->JumpTo(index);
        }
    });
    return layout.AddCustomRow(category, Move(row));
}

Result<SharedPtr<ui::Element>> MaterialParametersTab::MakeMaskCell(Allocator& allocator,
                                                                   usize index) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto stack =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!stack) {
        return ElementResult::Failure(stack.Error());
    }

    const WeakPtr<MaterialParametersTab> weak = WeakFromThis();
    ui::StackPanel::SlotArgs slots[ParametersMaskChannelCount];
    for (usize channel = 0; channel < ParametersMaskChannelCount; ++channel) {
        auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
        auto label =
            ui::MakePlainLabel(allocator, args_.details.shaper,
                               Text::FromValue(ParametersMaskNames[channel]), ui::NormalFontSize);
        if (!check || !label) {
            return ElementResult::Failure(!check ? check.Error() : label.Error());
        }

        if (auto labelled = check.Value()->AddLabel(label.Value()); !labelled) {
            return ElementResult::Failure(labelled.Error());
        }

        check.Value()->BindState(
            Delegate<ui::CheckState()>::CreateLambda([weak, index, channel]() noexcept {
                const SharedPtr<MaterialParametersTab> tab = weak.Lock();
                return tab && tab->ReadMask(index, channel) ? ui::CheckState::Checked
                                                            : ui::CheckState::Unchecked;
            }));
        check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [weak, index, channel](ui::CheckState state) noexcept {
                if (const SharedPtr<MaterialParametersTab> tab = weak.Lock()) {
                    tab->WriteMask(index, channel, state == ui::CheckState::Checked);
                }
            }));
        slots[channel].align = ui::StackAlignment::Center;
        slots[channel].content = SharedPtr<ui::Element>(check.Value());
    }

    Result<void> built = stack.Value()->Construct({.slots = slots});
    if (built) {
        built = stack.Value()->SetSpacing(ParametersMaskGap);
    }

    if (!built) {
        return ElementResult::Failure(built.Error());
    }

    return ElementResult::Success(SharedPtr<ui::Element>(stack.Value()));
}

void MaterialParametersTab::JumpTo(usize index) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (canvas && index < rows_.Size()) {
        const Guid nodes[] = {rows_[index].place.node};
        (void)canvas->ShowNodes(rows_[index].place.graph, nodes);
    }
}

bool MaterialParametersTab::IsReadOnly() const noexcept {
    return !args_.model || args_.model->IsReadOnly();
}

ObjectHandle MaterialParametersTab::Target(usize index) const noexcept {
    if (!nodes_ || index >= nodes_->Targets().Size()) {
        return {};
    }

    return nodes_->Targets()[index];
}

bool MaterialParametersTab::ReadMask(usize index, usize channel) const noexcept {
    const ObjectHandle target = Target(index);
    if (target.IsNull()) {
        return false;
    }

    ObjectRegistry& objects = nodes_->Document().History().Registry();
    auto borrow = objects.Resolve<GraphNodeObject>(objects.OwnerAccess(), target);
    auto node = borrow ? borrow.Value().Get() : Result<GraphNodeObject*>::Failure(borrow.Error());
    const auto* mask =
        node ? node.Value()->properties.Get<StaticComponentMaskParameterProperties>() : nullptr;
    return mask != nullptr && mask->*ParametersMaskFields[channel];
}

void MaterialParametersTab::WriteMask(usize index, usize channel, bool value) noexcept {
    const ObjectHandle target = Target(index);
    if (target.IsNull()) {
        return;
    }

    EditDocument& document = nodes_->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(objects, objects.OwnerAccess(), target,
                                        ParametersMaskPaths[channel], path);
        !parsed) {
        Log::Error(LogEditorMaterial, "The component mask field {Field} was not found ({Error})",
                   ParametersMaskPaths[channel], ErrorCodeName(parsed.Error()));
        return;
    }

    FieldValue written(allocator_);
    written.kind = ValueKind::Bool;
    written.boolean = value;
    CommandHeader header;
    header.document = document.Id();
    header.expectedRevision = AnyRevision;
    const ObjectHandle targets[] = {target};
    const CommandResult result = nodes_->Commands().SetProperty(
        header, targets, path.View(), written, nullptr, ParametersMaskTitle);
    if (!result.IsSuccess()) {
        Log::Error(LogEditorMaterial, "The component mask could not be changed ({Issue}, {Error})",
                   CommandIssueName(result.issue), ErrorCodeName(result.error));
    }
}

bool MaterialParametersTab::MaskDiffers(usize index, usize channel) const noexcept {
    const ObjectHandle target = Target(index);
    if (target.IsNull()) {
        return false;
    }

    ObjectRegistry& objects = nodes_->Document().History().Registry();
    PropertyPathBuffer path;
    return ParsePropertyPath(objects, objects.OwnerAccess(), target, ParametersMaskPaths[channel],
                             path) &&
           nodes_->Differs(target, path.View());
}

bool MaterialParametersTab::AnyMaskDiffers(usize index) const noexcept {
    for (usize channel = 0; channel < ParametersMaskChannelCount; ++channel) {
        if (MaskDiffers(index, channel)) {
            return true;
        }
    }

    return false;
}

void MaterialParametersTab::ResetMask(usize index) noexcept {
    if (Target(index).IsNull()) {
        return;
    }

    CommandHeader header;
    header.document = nodes_->Document().Id();
    header.expectedRevision = AnyRevision;
    const CommandResult begun = nodes_->Commands().BeginTransaction(header, ParametersResetTitle);
    if (!begun.IsSuccess()) {
        Log::Error(LogEditorMaterial, "The component mask could not be reset ({Issue}, {Error})",
                   CommandIssueName(begun.issue), ErrorCodeName(begun.error));
        return;
    }

    for (usize channel = 0; channel < ParametersMaskChannelCount; ++channel) {
        // 값이 둘뿐이라 새 노드의 값과 다르면 뒤집은 것이 그 값이다.
        if (MaskDiffers(index, channel)) {
            WriteMask(index, channel, !ReadMask(index, channel));
        }
    }

    header.transactionId = begun.transactionId;
    if (const CommandResult ended = nodes_->Commands().EndTransaction(header); !ended.IsSuccess()) {
        Log::Error(LogEditorMaterial, "The component mask could not be reset ({Issue}, {Error})",
                   CommandIssueName(ended.issue), ErrorCodeName(ended.error));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
