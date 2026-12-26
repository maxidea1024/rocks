#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayersTab.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialTemporaryAsset.h"
#include "MaterialLayerNode.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Text.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

namespace {

// 임시 인스턴스의 id를 머티리얼의 id에서 만드는 값이다.
constexpr StringView LayersInstanceDomain = "rocks.material-editor-layers";

struct LayerNodePlace {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
};

// 머티리얼에 하나뿐인 레이어 노드다. 없으면 비었다.
LayerNodePlace FindLayerNode(const nodegraph::GraphDocument& document, NamePool& names) noexcept {
    for (const StringView type : {AttributeLayersNodeTypeName, LayerStackNodeTypeName}) {
        const auto name = names.TryFind(type);
        if (!name) {
            continue;
        }

        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type == name.Value()) {
                    return {.graph = &graph, .node = &node};
                }
            }
        }
    }

    return {};
}

} // namespace

Result<ObjectHandle> MaterialLayersTab::Reader::OpenApplied(AssetId asset) noexcept {
    AppliedAssetReader* const applied = owner_.args_.applied;
    return applied == nullptr || asset == owner_.args_.asset
               ? Result<ObjectHandle>::Success(ObjectHandle{})
               : applied->OpenApplied(asset);
}

EditorPackageStamp MaterialLayersTab::Reader::StampApplied(AssetId asset) const noexcept {
    const AppliedAssetReader* const applied = owner_.args_.applied;
    return applied == nullptr || asset == owner_.args_.asset
               ? StampEditorPackage(*owner_.args_.packages, asset)
               : applied->StampApplied(asset);
}

MaterialLayersTab::MaterialLayersTab(Allocator& allocator) noexcept
    : allocator_(allocator), reader_(*this) {
}

MaterialLayersTab::~MaterialLayersTab() noexcept {
    Stop();
}

Result<void> MaterialLayersTab::Start(MaterialLayersTabArgs&& args) noexcept {
    const AssetDetailsArgs& details = args.details;
    if (panel_ || args.packages == nullptr || details.document == nullptr ||
        details.commands == nullptr || !details.shaper || !args.makeDetails.IsBound() ||
        args.catalog == nullptr || args.material.IsNull() || !args.model) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    panel_ = Move(panel.Value());
    args_ = Move(args);
    return Result<void>::Success();
}

void MaterialLayersTab::Stop() noexcept {
    Close();
    args_ = {};
}

bool MaterialLayersTab::NeedsFrames(bool canRead, bool isShown) const noexcept {
    return args_.model && canRead && isShown && !isBroken_ && (!editing_ || editing_->HasPending());
}

void MaterialLayersTab::Update(bool canRead, bool isShown) noexcept {
    if (!args_.model || !canRead || !isShown || isBroken_) {
        return;
    }

    if (!editing_) {
        if (auto opened = Open(); !opened) {
            Log::Error(LogEditorMaterial,
                       "The layers of the material {Asset} cannot be shown ({Error})", args_.asset,
                       ErrorCodeName(opened.Error()));
            Close();
            isBroken_ = true;
            return;
        }
    }

    editing_->Flush();
    details_->Update();
}

Result<void> MaterialLayersTab::Open() noexcept {
    const auto made = MakeInstance();
    return made ? MakeContent() : Result<void>::Failure(made.Error());
}

Result<void> MaterialLayersTab::MakeInstance() noexcept {
    EditorPackageSet& packages = *args_.packages;
    auto instance = UniquePtr<MaterialTemporaryAsset>::TryMake(allocator_, packages);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    instance_ = Move(instance.Value());
    const AssetId id{DeriveGuid(LayersInstanceDomain, args_.asset.value, Guid{})};
    if (auto made = instance_->Make(id, GeneratedType<MaterialInstance>::Id()); !made) {
        return made;
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.ResolveForWrite<MaterialInstance>(access, instance_->Object());
    auto target = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    return target ? registry.SetReference(access, instance_->Object(), target.Value()->parent,
                                          args_.material)
                  : Result<void>::Failure(target.Error());
}

Result<void> MaterialLayersTab::MakeContent() noexcept {
    EditorPackageSet& packages = *args_.packages;
    auto editing = UniquePtr<MaterialInstanceEditing>::TryMake(
        allocator_, allocator_, packages, *args_.catalog, *args_.details.commands, &reader_);
    auto details = SharedPtr<MaterialInstanceDetails>::TryMake(allocator_, allocator_);
    if (!editing || !details) {
        return Result<void>::Failure(!editing ? editing.Error() : details.Error());
    }

    editing_ = Move(editing.Value());
    details_ = Move(details.Value());
    if (auto started = editing_->Start(
            *args_.details.document, instance_->Object(),
            MaterialInstanceEditing::LayerWriter::CreateLambda(
                [this](StringView title, const MaterialLayerStackView& stack) noexcept {
                    return WriteLayers(title, stack);
                }));
        !started) {
        return started;
    }

    editing_->SetOnRejected(Move(args_.rejected));
    editing_->SetOnRowsChanged(MaterialInstanceEditing::ChangeHandler::CreateLambda(
        [this]() noexcept { details_->NoteRowsChanged(); }));
    MaterialInstanceDetailsArgs content;
    content.details = args_.details;
    content.makeDetails = AssetDetailsFactory::CreateLambda(
        [this](const AssetDetailsArgs& made) noexcept { return args_.makeDetails.Execute(made); });
    content.editing = editing_.Get();
    content.view = MaterialInstanceDetailsView::Layers;
    content.packages = &packages;
    content.catalog = &args_.catalog->Catalog();
    // 쓰이지 않는 파라미터도 보인다(UE의 머티리얼 창에는 거르기가 없다).
    content.filter = {.showInactive = true};
    content.readPath = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
        [this](AssetId asset, String& out) noexcept {
            return args_.readPath.IsBound() ? args_.readPath.Execute(asset, out)
                                            : Result<void>::Failure(ErrorCode::NotFound);
        });
    content.platform = {.writeClipboardText = &platform::WriteClipboardText};
    if (auto started = details_->Start(Move(content)); !started) {
        return started;
    }

    return panel_->TryAddChild(details_->Element());
}

void MaterialLayersTab::Close() noexcept {
    // 화면이 적던 이름을 놓으며 쓸 수 있어 편집보다 먼저 놓는다.
    if (details_) {
        details_->Stop();
        details_.Reset();
    }

    editing_.Reset();
    instance_.Reset();
}

Result<void> MaterialLayersTab::WriteLayers(StringView title,
                                            const MaterialLayerStackView& stack) noexcept {
    nodegraph::GraphCommandList list(allocator_);
    Array<uint8> record(allocator_);
    {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        NamePool& names = *args_.packages->Registry().Names();
        const LayerNodePlace place = FindLayerNode(view.Document(), names);
        const material::MaterialNodeDefinition* definition =
            place.node != nullptr ? args_.catalog->Catalog().Find(place.node->type) : nullptr;
        if (definition == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto replaced = ReplaceMaterialNodeLayers(allocator_, place.node->properties.bytes.View(),
                                                  definition->propertiesSchema(), stack);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        record = Move(replaced.Value());
        if (auto added = list.SetNodeProperties(place.graph->id, place.node->id, record.View());
            !added) {
            return added;
        }
    }

    const GraphEditResult done = args_.model->Execute(list, Text::FromValue(title));
    if (done.IsSuccess()) {
        return Result<void>::Success();
    }

    // 거절에는 오류 값이 없을 수 있다.
    return Result<void>::Failure(done.error != ErrorCode::None ? done.error
                                                               : ErrorCode::InvalidArgument);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
