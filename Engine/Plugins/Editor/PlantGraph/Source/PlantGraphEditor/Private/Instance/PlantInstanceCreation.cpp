#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantInstanceCreation.h"

#include "../PlantGraphEditorLog.h"
#include "../Window/PlantAssetCreation.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::plant {

namespace {

constexpr StringView GraphAssetMenu = "AssetBrowser.AssetContextMenu.PlantGraph";
constexpr StringView GraphAssetSection = "GetAssetActions";
constexpr StringView InstanceSuffix = "_Inst";
constexpr TextLiteral GraphActionsText =
    Loc("PlantGraphEditor.Instance.GraphActions", "Plant Graph Actions");
constexpr TextLiteral CreateInstanceText =
    Loc("PlantGraphEditor.Instance.Create", "Create Plant Graph Instance");
constexpr TextLiteral CreateInstanceToolTip =
    Loc("PlantGraphEditor.Instance.CreateToolTip",
        "Creates a variation that changes only the parameters of this graph.");
constexpr ui::VectorImageKey InstanceMenuIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/PlantGraphInstance");

} // namespace

void PlantInstanceCreation::Connect(editor::ShellExtensions& extensions,
                                    editor::EditorNotifications& notifications) noexcept {
    extensions_ = &extensions;
    notifications_ = &notifications;
}

void PlantInstanceCreation::Release() noexcept {
    naming_.Reset();
    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<void> PlantInstanceCreation::RegisterMenu(editor::MenuRegistry& menus,
                                                 const editor::MenuOwnerToken& owner) noexcept {
    return menus.AddDynamicSection(
        owner, GraphAssetMenu,
        {.name = GraphAssetSection,
         .heading = Text(GraphActionsText),
         .insert = {.position = editor::MenuInsertPosition::First}},
        {.menu = editor::MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const editor::MenuFillContext& context) noexcept {
                 return FillMenu(menu, context);
             })});
}

Result<void> PlantInstanceCreation::FillMenu(ui::MenuBuilder& menu,
                                             const editor::MenuFillContext& context) noexcept {
    const auto* const selected = context.Find<editor::AssetContextMenuContext>();
    // 메뉴 편집기의 미리 보기에는 고른 에셋이 없다.
    if (selected == nullptr) {
        return Result<void>::Success();
    }

    // 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다.
    auto graphs = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
    if (!graphs) {
        return Result<void>::Failure(graphs.Error());
    }

    if (auto copied = graphs.Value()->TryAppend(selected->assets); !copied) {
        return copied;
    }

    menu.AddEntry(Text(CreateInstanceText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, asked = graphs.Value(), browsing = selected->browsing]() noexcept {
                           CreateFrom(asked->View(), browsing);
                       }),
                   .icon = InstanceMenuIcon,
                   .toolTip = Text(CreateInstanceToolTip)});
    return Result<void>::Success();
}

Result<AssetId> PlantInstanceCreation::Create(const editor::AssetCreateArgs& args,
                                              AssetId graph) noexcept {
    const auto init = editor::AssetCreateInitializer::CreateLambda(
        [graph](const editor::AssetCreateInitArgs& made) noexcept {
            return graph.IsNull()
                       ? Result<void>::Success()
                       : editor::WriteObject<PlantGraphInstance>(
                             made.packages.Registry(), made.packages.Access(), made.object,
                             [graph](PlantGraphInstance& instance) noexcept {
                                 return instance.graph.TryAssign(graph, StringView());
                             });
        });
    return CreatePlantAsset(allocator_, extensions_, notifications_, args, init);
}

void PlantInstanceCreation::CreateFrom(Span<const AssetId> graphs,
                                       editor::ShellAssetBrowsing* browsing) noexcept {
    editor::EditorAssetSession* const session =
        extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogPlantGraphEditor,
                   "A plant graph instance needs an open editor asset session");
        return;
    }

    const TypeId type = ObjectTypeIdOf<PlantGraphInstance>();
    Array<AssetId> made(allocator_);
    String folder(allocator_);
    String name(allocator_);
    for (const AssetId graph : graphs) {
        auto done = editor::SuggestSiblingAssetPath(*session, graph, {.suffix = InstanceSuffix},
                                                    folder, name);
        if (done && graphs.Size() == 1 && browsing != nullptr) {
            auto begun = browsing->BeginCreate(
                {.folder = folder.View(),
                 .name = name.View(),
                 .type = type,
                 .create = editor::AssetCreator::CreateLambda(
                     [this, graph](const editor::AssetCreateArgs& args) noexcept {
                         return Create(args, graph);
                     })});
            if (begun) {
                naming_ = Move(begun.Value());
            } else {
                done = Result<void>::Failure(begun.Error());
            }
        } else if (done) {
            done = folder.TryAppend("/");
            done = done ? folder.TryAppend(name.View()) : Move(done);
            // 만들기의 실패는 Create가 알린다.
            const Result<AssetId> created =
                done ? Create({.path = folder.View(), .type = type}, graph)
                     : Result<AssetId>::Failure(done.Error());
            if (created) {
                (void)made.TryPushBack(created.Value());
            }
        }

        if (!done) {
            Log::Error(LogPlantGraphEditor,
                       "An instance of the plant graph {Asset} could not be named ({Error})", graph,
                       ErrorCodeName(done.Error()));
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(made.View());
    }
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
