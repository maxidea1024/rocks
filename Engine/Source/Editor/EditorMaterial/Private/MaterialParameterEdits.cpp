#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMaterialLog.h"
#include "MaterialGraphBinding.h"
#include "MaterialParameterEdits.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>

namespace rocks::editor {

namespace {

// 이 이름의 변경이다. 없으면 null이다.
const MaterialParameterChange* FindChange(Span<const MaterialParameterChange> changes,
                                          Name name) noexcept {
    for (const MaterialParameterChange& change : changes) {
        if (!name.IsNone() && IsSameNameText(change.from, name)) {
            return &change;
        }
    }

    return nullptr;
}

// 열린 머티리얼의 대표 객체다. 오류: 열리지 않음 NotFound, 머티리얼이 아님 TypeMismatch.
Result<ObjectHandle> FindMaterial(EditorPackageSet& packages, AssetId material) noexcept {
    const EditorPackageInfo* const info = packages.Find(material);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto object = registry.FindChild(access, info->package, StringView());
    if (!object) {
        return object;
    }

    const auto type = registry.AcquireType(access, object.Value());
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }

    return type.Value().Schema().id == ObjectTypeIdOf<Material>()
               ? Move(object)
               : Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
}

// 그래프를 훑어 고칠 명령을 모은다.
class CommandBuilder {
public:
    CommandBuilder(Allocator& allocator, EditorPackageSet& packages,
                   Span<const MaterialParameterChange> changes,
                   nodegraph::GraphCommandList& commands) noexcept
        : allocator_(allocator), registry_(packages.Registry()), access_(packages.Access()),
          changes_(changes), commands_(commands) {
    }

    Result<void> Add(const nodegraph::GraphDocument& document) noexcept {
        NamePool& names = *registry_.Names();
        // 풀에 없는 종류는 문서에도 없다.
        const auto scalar = names.TryFind("Material.ScalarParameter");
        const auto row = names.TryFind("Material.CurveAtlasRowParameter");
        for (const nodegraph::Graph& graph : document.graphs) {
            Array<Guid> removed(allocator_);
            for (const nodegraph::GraphNode& node : graph.nodes) {
                Result<void> added = Result<void>::Success();
                if (scalar && node.type == scalar.Value()) {
                    added = AddNode<material::ScalarParameterProperties>(graph.id, node, removed);
                } else if (row && node.type == row.Value()) {
                    added = AddNode<material::CurveAtlasRowParameterProperties>(graph.id, node,
                                                                                removed);
                }

                if (!added) {
                    return added;
                }
            }

            if (!removed.IsEmpty()) {
                if (auto added = commands_.RemoveNodes(graph.id, removed.View()); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    template <class Properties>
    Result<void> AddNode(Guid graph, const nodegraph::GraphNode& node,
                         Array<Guid>& removed) noexcept {
        auto type =
            registry_.Types().AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        Properties properties;
        if (auto loaded = LoadStructRecord(allocator_, registry_, access_,
                                           node.properties.bytes.View(), type.Value(), &properties);
            !loaded) {
            return loaded;
        }

        const MaterialParameterChange* const change =
            FindChange(changes_, properties.parameterName);
        if (change == nullptr) {
            return Result<void>::Success();
        }

        if (change->to.IsNone()) {
            return removed.TryPushBack(node.id);
        }

        properties.parameterName = change->to;
        const auto saved =
            SaveStructRecord(allocator_, registry_, access_, type.Value(), &properties);
        return saved ? commands_.SetNodeProperties(graph, node.id, saved.Value().View())
                     : Result<void>::Failure(saved.Error());
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Span<const MaterialParameterChange> changes_;
    nodegraph::GraphCommandList& commands_;
};

ErrorCode ErrorOf(const CommandResult& result) noexcept {
    if (result.issue == CommandIssue::ReadOnly) {
        return ErrorCode::PermissionDenied;
    }

    return result.error == ErrorCode::None ? ErrorCode::InvalidArgument : result.error;
}

} // namespace

MaterialParameterEdits::MaterialParameterEdits(Allocator& allocator, Host&& host) noexcept
    : allocator_(allocator), host_(Move(host)) {
}

Result<void> MaterialParameterEdits::Open(AssetId material) noexcept {
    GraphEditing* const graphs = host_.graphs.Execute();
    if (graphs == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetEditing& assets = graphs->Assets();
    const auto object = FindMaterial(assets.Set(), material);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    const auto nodeTypes = host_.nodeTypes.Execute();
    if (!nodeTypes) {
        return Result<void>::Failure(nodeTypes.Error());
    }

    const bool hadDocument = assets.FindDocument(material) != nullptr;
    const auto document = assets.OpenDocument(material);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    const auto session = graphs->Open(document.Value()->Id(), object.Value(),
                                      MakeMaterialGraphBinding(*nodeTypes.Value()));
    if (session) {
        return Result<void>::Success();
    }

    if (!hadDocument) {
        if (auto closed = assets.CloseDocument(*document.Value()); !closed) {
            Log::Warning(LogEditorMaterial,
                         "The document of the material {Asset} could not be closed ({Error})",
                         material, ErrorCodeName(closed.Error()));
        }
    }

    return Result<void>::Failure(session.Error());
}

Result<void> MaterialParameterEdits::Change(AssetId material,
                                            Span<const MaterialParameterChange> changes,
                                            StringView title) noexcept {
    GraphEditing* const graphs = host_.graphs.Execute();
    if (graphs == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const uint64 transaction = graphs->History().OpenId();
    if (transaction == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetEditing& assets = graphs->Assets();
    const auto object = FindMaterial(assets.Set(), material);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    const AssetDocument* const document = assets.FindDocument(material);
    GraphEditSession* const session = graphs->Find(material, object.Value());
    if (document == nullptr || session == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::GraphCommandList commands(allocator_);
    {
        // 읽는 동안에는 고칠 수 없으므로 실행하기 전에 놓는다.
        const auto read = session->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        CommandBuilder builder(allocator_, assets.Set(), changes, commands);
        if (auto built = builder.Add(read.Value().Document()); !built) {
            return built;
        }
    }

    if (commands.Size() == 0) {
        return Result<void>::Success();
    }

    nodegraph::GraphCommandFailure failure;
    const CommandResult done =
        GraphCommands(*graphs).Execute({.document = document->Id(), .transactionId = transaction},
                                       object.Value(), commands, title, &failure);
    if (done.IsSuccess()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorMaterial,
                 "The parameters of the material {Asset} could not be changed ({Error}, {Issue}, "
                 "{Reason})",
                 material, ErrorCodeName(ErrorOf(done)), CommandIssueName(done.issue),
                 StringView(nodegraph::GraphCommandReasonName(failure.reason)));
    return Result<void>::Failure(ErrorOf(done));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
