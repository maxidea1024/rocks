#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphValidation.h>
#include <Object/PropertyPath.h>

// 그래프 편집 시험이 함께 쓰는 장면이다(GraphEditingTests·GraphNodeEditingTests).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::graph_editing_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using asset_fixture::EditableGraphAsset;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::GraphBinding;
using editor::GraphCommands;
using editor::GraphEditing;
using editor::GraphEditSession;
using editor::MakeGraphBinding;
using editor::TransactionHistory;
using editor::TransactionLimits;

inline constexpr uint64 HeroGraphId = 3150;
inline constexpr uint64 OtherGraphId = 3151;
// 시험이 더하는 노드 id다.
inline constexpr Guid AddedNode = Id(500);

inline CommandIssue RejectedIssue(const CommandResult& result) noexcept {
    return result.status == CommandStatus::Rejected ? result.issue : CommandIssue::None;
}

inline FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

// 그래프 편집 장면이다: 디스크 임시 루트(잠금), 메모리 Content, 그래프 시험 에셋 패키지 둘(Hero·
// Other), 시험 노드 종류(에셋 Registry의 Name pool), 문서 표·값 명령, AssetEditing·GraphEditing·
// 그래프 명령.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("graph-editing"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), nodes(env.names), documents(env.allocator),
          commands(env.allocator, documents) {
    }

    ~Scene() {
        // 그래프 명령·표를 AssetEditing보다 먼저 부순다(GraphEditing 수명 규칙).
        graphCommands = UniquePtr<GraphCommands>();
        graphs = UniquePtr<GraphEditing>();
    }

    bool Start(AssetEnv& env, TransactionLimits limits = {}) noexcept {
        if (!nodes.ready || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        if (!CreateSaved(env, "/Game/Graph/Hero", HeroGraphId) ||
            !CreateSaved(env, "/Game/Graph/Other", OtherGraphId)) {
            return false;
        }

        auto editingMade =
            UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents, limits);
        if (!editingMade || !editingMade.Value()->Start()) {
            return false;
        }

        editing = Move(editingMade.Value());
        auto graphsMade =
            UniquePtr<GraphEditing>::TryMake(allocator, allocator, *editing, documents);
        if (!graphsMade || !graphsMade.Value()->Start()) {
            return false;
        }

        graphs = Move(graphsMade.Value());
        auto commandsMade = UniquePtr<GraphCommands>::TryMake(allocator, *graphs);
        if (!commandsMade) {
            return false;
        }

        graphCommands = Move(commandsMade.Value());
        binding =
            MakeGraphBinding<EditableGraphAsset, &EditableGraphAsset::graph,
                             &EditableGraphAsset::layout>(nodes.registry, "graph", "layout", &ids);
        return binding.IsValid();
    }

    bool CreateSaved(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path &&
               set->Create(path.Value(), GeneratedType<EditableGraphAsset>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    AssetDocument* Open(uint64 id) noexcept {
        auto opened = editing->OpenDocument(FixedId(id));
        return opened ? opened.Value() : nullptr;
    }

    ObjectHandle Representative(uint64 id) noexcept {
        return RepresentativeOf(*set, id);
    }

    // 표본 문서(NodeGraph 시험 Sample)를 id 에셋의 그래프 필드에 넣는다(세션을 열기 전).
    bool Seed(uint64 id) noexcept {
        Sample sample(nodes);
        return WithBorrow<EditableGraphAsset>(
            set->Registry(), Representative(id), [&](EditableGraphAsset& asset) noexcept {
                return CloneGraphDocument(sample.document, asset.graph).IsOk() &&
                       CloneGraphDocumentLayout(sample.layout, asset.layout).IsOk();
            });
    }

    GraphEditSession* OpenSession(AssetDocument& document, uint64 id) noexcept {
        auto opened = graphs->Open(document.Id(), Representative(id), binding);
        return opened ? opened.Value() : nullptr;
    }

    // 세션 문서·배치의 바이트다(읽기 잡기 안에서).
    Array<uint8> Bytes(GraphEditSession& session) noexcept {
        auto read = session.Read();
        if (!read) {
            return Array<uint8>(nodes.allocator);
        }

        return DocumentBytes(nodes, read.Value().Document(), read.Value().Layout());
    }

    // 세션 문서가 불변식을 지키는지다.
    bool Valid(GraphEditSession& session) noexcept {
        auto read = session.Read();
        if (!read) {
            return false;
        }

        GraphViolationList violations(nodes.allocator);
        return Validate(nodes, read.Value().Document(), &read.Value().Layout(), violations)
                   .IsOk() &&
               violations.items.IsEmpty();
    }

    int32 Level(uint64 id) noexcept {
        int32 value = -1;
        (void)WithBorrow<EditableGraphAsset>(set->Registry(), Representative(id),
                                             [&](EditableGraphAsset& asset) noexcept {
                                                 value = asset.level;
                                                 return true;
                                             });
        return value;
    }

    CommandHeader Header(const AssetDocument& document, uint64 transaction = 0) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        header.expectedRevision = AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    CommandResult SetLevel(AssetDocument& document, uint64 id, int32 value,
                           uint64 transaction = 0) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(set->Registry(), set->Access(), Representative(id), "level", path)
                 .IsOk()) {
            CommandResult failed;
            failed.status = CommandStatus::Failed;
            return failed;
        }

        const ObjectHandle targets[] = {Representative(id)};
        return commands.SetProperty(Header(document, transaction), targets, path.View(),
                                    Int32Value(allocator, value));
    }

    // 주 그래프에 Add 노드를 더하고 ParamB.Value → Add.A로 잇는 목록이다.
    GraphCommandList AddAndConnect(Guid node = AddedNode) noexcept {
        GraphCommandList list(nodes.allocator);
        (void)list.AddNode(SampleMain, MakeNode(nodes, node, nodes.typeAdd),
                           MakeLayout(nodes, node, 40, 80));
        (void)list.Connect(SampleMain, MakeEdge(SampleParamB, nodes.pinValue, node, nodes.pinA));
        return list;
    }

    // 노드 배치를 옮기는 목록이다.
    GraphCommandList MoveTo(Guid node, float x) noexcept {
        GraphCommandList list(nodes.allocator);
        (void)list.SetLayout(SampleMain, node, MakeLayout(nodes, node, x, 10));
        return list;
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    TestEnv nodes;
    SeededGraphIdSource ids{TestIdSeed, Id(0x47E)};
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    // 집합보다 먼저 부순다(멤버 역순). 그래프 표·명령은 소멸자가 먼저 부순다.
    UniquePtr<AssetEditing> editing;
    UniquePtr<GraphEditing> graphs;
    UniquePtr<GraphCommands> graphCommands;
    GraphBinding binding;
    uint64 requests = 0;
};

} // namespace rocks::graph_editing_test

#endif
