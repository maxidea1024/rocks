#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/MaterialGraphBinding.h"
#include "../Private/MaterialParameterEdits.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/VectorParameterProperties.generated.h>
#include <NodeGraph/GraphFold.h>
#include <NodeGraph/GraphIdSource.h>
#include <Object/NativeClass.h>
#include <ObjectSerialization/StructRecord.h>

// 머티리얼의 스칼라 파라미터를 화면 없이 고치는 시험이다(Docs/Design/MeshEditor 17.12절 MX9h3 5):
// 노드 종류 둘, 하위 그래프, 이름과 지우기, 나머지 속성, 실행 취소, 다른 에셋과 한 기록, 세션과
// 기록이 없을 때.
namespace material_parameter_edits_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::EditDocuments;
using editor::GraphCommands;
using editor::GraphEditing;
using editor::GraphEditSession;
using editor::MaterialParameterChange;
using editor::MaterialParameterEdits;

namespace {

constexpr uint64 GlowId = 8101;
constexpr uint64 InstanceId = 8102;
constexpr uint64 OtherId = 8103;
constexpr Guid MainId{0x10, 1};
constexpr Guid OutputId{0x20, 1};
constexpr Guid SmileId{0x20, 2};
constexpr Guid RowId{0x20, 3};
constexpr Guid TintId{0x20, 4};
constexpr Guid LowerId{0x20, 5};
constexpr float SmileDefault = 0.25f;

// 머티리얼 /Game/M_Glow: ScalarParameter "Smile"·"Wink", CurveAtlasRowParameter "SMILE",
// VectorParameter "Smile". "Wink" 노드는 하위 그래프로 접혀 있다.
struct ParameterBench {
    ParameterBench() noexcept
        : assets(env, "material-parameters", "material-parameters-engine"),
          documents(env.allocator), catalog(env.allocator, env.names),
          edits(env.allocator,
                {.graphs = Delegate<GraphEditing*()>::CreateLambda(
                     [this]() noexcept { return hasGraphs ? graphs.Get() : nullptr; }),
                 .nodeTypes = Delegate<Result<nodegraph::NodeTypeRegistry*>()>::CreateLambda(
                     [this]() noexcept {
                         return Result<nodegraph::NodeTypeRegistry*>::Success(
                             &catalog.MutableRegistry());
                     })}) {
        if (!env.Ready() || !RegisterMaterialTypes(env.modules) || !catalog.Initialize() ||
            !assets.Prepare(env, nullptr) || !assets.Open(env) ||
            !Create("/Game/M_Glow", ObjectTypeIdOf<Material>(), GlowId) ||
            !Create("/Game/MI_Glow", ObjectTypeIdOf<MaterialInstance>(), InstanceId) ||
            !Create("/Game/M_Other", ObjectTypeIdOf<Material>(), OtherId)) {
            return;
        }

        auto made =
            UniquePtr<AssetEditing>::TryMake(env.allocator, env.allocator, Packages(), documents);
        if (!made || !made.Value()->Start()) {
            return;
        }

        editing = Move(made.Value());
        auto madeGraphs =
            UniquePtr<GraphEditing>::TryMake(env.allocator, env.allocator, *editing, documents);
        if (!madeGraphs || !madeGraphs.Value()->Start()) {
            return;
        }

        graphs = Move(madeGraphs.Value());
        material = RepresentativeOf(Packages(), GlowId);
        ready = !material.IsNull() && Fill() && FoldLower();
    }

    ~ParameterBench() noexcept {
        graphs.Reset();
        editing.Reset();
    }

    EditorPackageSet& Packages() noexcept {
        return assets.session.Packages();
    }

    ObjectRegistry& Registry() noexcept {
        return Packages().Registry();
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool Create(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path && Packages().Create(path.Value(), type, FixedId(id)).IsOk();
    }

    template <class Properties>
    bool Add(nodegraph::Graph& graph, Guid id, StringView type,
             const Properties& properties) noexcept {
        auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!lease) {
            return false;
        }

        auto saved = SaveStructRecord(env.allocator, Registry(), Packages().Access(), lease.Value(),
                                      &properties);
        nodegraph::GraphNode node(Registry().ObjectAllocator());
        node.id = id;
        node.type = Of(type);
        node.typeSchemaVersion = 1;
        return saved && node.properties.bytes.TryAppend(saved.Value().View()) &&
               graph.nodes.TryPushBack(Move(node));
    }

    bool Fill() noexcept {
        auto borrowed = Registry().ResolveForWrite<Material>(Packages().Access(), material);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        nodegraph::GraphDocument& document = value.Value()->graph;
        document.graphs.Clear();
        document.domain = Of("Material");
        document.mainGraph = MainId;
        nodegraph::Graph main(Registry().ObjectAllocator());
        main.id = MainId;
        nodegraph::GraphNode output(Registry().ObjectAllocator());
        output.id = OutputId;
        output.type = Of("Material.Output");
        output.typeSchemaVersion = 1;
        material::ScalarParameterProperties smile;
        smile.parameterName = Of("Smile");
        smile.defaultValue = SmileDefault;
        material::CurveAtlasRowParameterProperties row;
        row.parameterName = Of("SMILE");
        material::VectorParameterProperties tint(env.allocator);
        tint.parameterName = Of("Smile");
        material::ScalarParameterProperties lower;
        lower.parameterName = Of("Wink");
        return main.nodes.TryPushBack(Move(output)) &&
               Add(main, SmileId, "Material.ScalarParameter", smile) &&
               Add(main, RowId, "Material.CurveAtlasRowParameter", row) &&
               Add(main, TintId, "Material.VectorParameter", tint) &&
               Add(main, LowerId, "Material.ScalarParameter", lower) &&
               Place(main, value.Value()->layout) && document.graphs.TryPushBack(Move(main));
    }

    // 세션은 노드마다 배치가 있어야 열린다.
    bool Place(const nodegraph::Graph& graph, nodegraph::GraphDocumentLayout& layout) noexcept {
        nodegraph::GraphLayout placed(Registry().ObjectAllocator());
        placed.graph = graph.id;
        for (const nodegraph::GraphNode& node : graph.nodes) {
            nodegraph::NodeLayout at(Registry().ObjectAllocator());
            at.node = node.id;
            if (!placed.nodes.TryPushBack(Move(at))) {
                return false;
            }
        }

        layout.graphs.Clear();
        return layout.graphs.TryPushBack(Move(placed)).IsOk();
    }

    // LowerId 노드를 하위 그래프로 접고, 세션과 기록 없이 시작하도록 닫는다.
    bool FoldLower() noexcept {
        auto document = editing->OpenDocument(FixedId(GlowId));
        if (!document) {
            return false;
        }

        auto session = graphs->Open(document.Value()->Id(), material,
                                    editor::MakeMaterialGraphBinding(catalog.MutableRegistry()));
        if (!session) {
            return false;
        }

        nodegraph::SeededGraphIdSource ids(7, FixedId(GlowId).value);
        nodegraph::GraphCommandList list(env.allocator);
        {
            const auto read = session.Value()->Read();
            const Guid fold[] = {LowerId};
            if (!read || !BuildCollapseCommands(read.Value().View(), &read.Value().Layout(), MainId,
                                                fold, ids, list)) {
                return false;
            }
        }

        return GraphCommands(*graphs)
                   .Execute({.document = document.Value()->Id()}, material, list)
                   .IsSuccess() &&
               graphs->CloseSessions(catalog.Registry()).IsOk() &&
               editing->CloseDocument(*document.Value()).IsOk();
    }

    // 기록 하나 안에서 고친다. 실패하면 취소한다.
    Result<void> Change(Span<const MaterialParameterChange> changes) noexcept {
        const auto begun = editing->History().Begin("Test");
        if (!begun) {
            return Result<void>::Failure(begun.Error());
        }

        auto done = edits.Change(FixedId(GlowId), changes, "Test");
        if (!done) {
            (void)editor::CancelFailedEdit(editing->History(), begun.Value(), "Test");
            return done;
        }

        return editing->History().End(begun.Value());
    }

    template <class Fn>
    bool Read(Fn&& fn) noexcept {
        auto borrowed = Registry().Resolve<Material>(Packages().Access(), material);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(value.Value()->graph);
    }

    // 스칼라 파라미터 노드의 이름을 그래프와 노드의 차례로 이은 것이 expected인지다. 대소문자도
    // 본다.
    bool Lists(StringView expected) noexcept {
        return Read([&](const nodegraph::GraphDocument& document) noexcept {
            String text(env.allocator);
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    material::ScalarParameterProperties scalar;
                    material::CurveAtlasRowParameterProperties row;
                    Name name;
                    if (node.type == Of("Material.ScalarParameter") && Load(node, scalar)) {
                        name = scalar.parameterName;
                    } else if (node.type == Of("Material.CurveAtlasRowParameter") &&
                               Load(node, row)) {
                        name = row.parameterName;
                    } else {
                        continue;
                    }

                    const auto lease = env.names.Acquire(name);
                    if (!lease || (!text.IsEmpty() && !text.TryAppend(",")) ||
                        !text.TryAppend(lease.Value().View())) {
                        return false;
                    }
                }
            }

            return text.View() == expected;
        });
    }

    template <class Properties>
    bool Load(const nodegraph::GraphNode& node, Properties& out) noexcept {
        auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        return lease && LoadStructRecord(env.allocator, Registry(), Packages().Access(),
                                         node.properties.bytes.View(), lease.Value(), &out)
                            .IsOk();
    }

    // 노드 id의 속성이다. 노드가 없으면 거짓이다.
    template <class Properties>
    bool ReadNode(Guid id, Properties& out) noexcept {
        return Read([&](const nodegraph::GraphDocument& document) noexcept {
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    if (node.id == id) {
                        return Load(node, out);
                    }
                }
            }

            return false;
        });
    }

    // 함께 고칠 다른 머티리얼의 그래프 종류다. 처음은 비어 있다.
    Name OtherDomain() noexcept {
        auto borrowed = Registry().Resolve<Material>(Packages().Access(),
                                                     RepresentativeOf(Packages(), OtherId));
        auto value =
            borrowed ? borrowed.Value().Get() : Result<Material*>::Failure(borrowed.Error());
        CHECK(value.IsOk());
        return value ? value.Value()->graph.domain : Name();
    }

    // 다른 머티리얼 하나와 함께 기록 하나로 고친다. error가 있으면 다 고친 뒤 실패한다.
    Result<void> ChangeBoth(Span<const MaterialParameterChange> changes, ErrorCode error) noexcept {
        const ObjectHandle other[] = {RepresentativeOf(Packages(), OtherId)};
        return editor::EditRecorded(
            editing->History(), Packages(), "Both", other,
            editor::RecordedWrite::CreateLambda([&]() noexcept -> Result<void> {
                {
                    auto borrowed =
                        Registry().ResolveForWrite<Material>(Packages().Access(), other[0]);
                    auto value = borrowed ? borrowed.Value().Get()
                                          : Result<Material*>::Failure(borrowed.Error());
                    if (!value) {
                        return Result<void>::Failure(value.Error());
                    }

                    value.Value()->graph.domain = Of("Changed");
                }

                auto done = edits.Change(FixedId(GlowId), changes, "Both");
                return done && error != ErrorCode::None ? Result<void>::Failure(error) : Move(done);
            }));
    }

    AssetEnv env;
    SessionScene assets;
    EditDocuments documents;
    MaterialCookCatalog catalog;
    UniquePtr<AssetEditing> editing;
    UniquePtr<GraphEditing> graphs;
    MaterialParameterEdits edits;
    ObjectHandle material;
    bool hasGraphs = true;
    bool ready = false;
};

} // namespace

// 두 종류의 노드를 함께 바꾼다. 대소문자만 다른 이름도 같은 파라미터다. 나머지 속성과 다른 종류의
// 노드는 그대로다.
TEST(MaterialParameterEdits_Renames) {
    ParameterBench bench;
    REQUIRE(bench.ready && bench.Lists("Smile,SMILE,Wink"));
    REQUIRE(bench.edits.Open(FixedId(GlowId)));
    const MaterialParameterChange changes[] = {{.from = bench.Of("Smile"), .to = bench.Of("Grin")}};
    REQUIRE(bench.Change(changes));
    CHECK(bench.Lists("Grin,Grin,Wink"));
    material::ScalarParameterProperties smile;
    material::CurveAtlasRowParameterProperties row;
    material::VectorParameterProperties tint(bench.env.allocator);
    REQUIRE(bench.ReadNode(SmileId, smile) && bench.ReadNode(RowId, row) &&
            bench.ReadNode(TintId, tint));
    CHECK(smile.parameterName == bench.Of("Grin") && smile.defaultValue == SmileDefault);
    CHECK(row.parameterName == bench.Of("Grin") && tint.parameterName == bench.Of("Smile"));
    REQUIRE(bench.editing->History().Undo());
    CHECK(bench.Lists("Smile,SMILE,Wink"));
    REQUIRE(bench.editing->History().Redo());
    CHECK(bench.Lists("Grin,Grin,Wink"));
}

// 다른 에셋의 편집과 기록 하나로 묶인다: 실행 취소 한 번이면 둘 다 돌아오고, 실패하면 둘 다
// 그대로다.
TEST(MaterialParameterEdits_JoinsRecordedEdit) {
    ParameterBench bench;
    REQUIRE(bench.ready && bench.edits.Open(FixedId(GlowId)));
    editor::TransactionHistory& history = bench.editing->History();
    const usize records = history.UndoCount();
    const MaterialParameterChange changes[] = {{.from = bench.Of("Smile"), .to = bench.Of("Grin")}};
    CHECK(bench.ChangeBoth(changes, ErrorCode::Unsupported).Error() == ErrorCode::Unsupported);
    CHECK(bench.Lists("Smile,SMILE,Wink") && bench.OtherDomain().IsNone() &&
          history.UndoCount() == records && history.OpenId() == 0);
    REQUIRE(bench.ChangeBoth(changes, ErrorCode::None));
    CHECK(bench.Lists("Grin,Grin,Wink") && bench.OtherDomain() == bench.Of("Changed") &&
          history.UndoCount() == records + 1);
    REQUIRE(history.Undo());
    CHECK(bench.Lists("Smile,SMILE,Wink") && bench.OtherDomain().IsNone());
    REQUIRE(history.Redo());
    CHECK(bench.Lists("Grin,Grin,Wink") && bench.OtherDomain() == bench.Of("Changed"));
}

// 하위 그래프의 노드도 고치고, 새 이름이 None이면 노드를 지운다.
TEST(MaterialParameterEdits_RemovesInSubgraphs) {
    ParameterBench bench;
    REQUIRE(bench.ready && bench.edits.Open(FixedId(GlowId)));
    CHECK(bench.Read([](const nodegraph::GraphDocument& document) noexcept {
        return document.graphs.Size() == 2;
    }));
    const MaterialParameterChange lower[] = {{.from = bench.Of("Wink"), .to = bench.Of("Blink")}};
    REQUIRE(bench.Change(lower));
    CHECK(bench.Lists("Smile,SMILE,Blink"));
    const MaterialParameterChange removed[] = {{.from = bench.Of("Smile")},
                                               {.from = bench.Of("Blink")}};
    REQUIRE(bench.Change(removed));
    material::ScalarParameterProperties smile;
    material::VectorParameterProperties tint(bench.env.allocator);
    CHECK(bench.Lists("") && !bench.ReadNode(SmileId, smile) && bench.ReadNode(TintId, tint));
    REQUIRE(bench.editing->History().Undo());
    CHECK(bench.Lists("Smile,SMILE,Blink") && bench.ReadNode(SmileId, smile) &&
          smile.defaultValue == SmileDefault);
}

// 맞는 노드가 없으면 고치지 않는다.
TEST(MaterialParameterEdits_LeavesOtherNames) {
    ParameterBench bench;
    REQUIRE(bench.ready && bench.edits.Open(FixedId(GlowId)));
    const usize records = bench.editing->History().UndoCount();
    const MaterialParameterChange changes[] = {{.from = bench.Of("Frown"), .to = bench.Of("Grin")}};
    REQUIRE(bench.Change(changes));
    CHECK(bench.Lists("Smile,SMILE,Wink") && bench.editing->History().UndoCount() == records);
}

// 셸의 편집, 머티리얼, 세션, 열린 기록이 하나라도 없으면 고치지 않는다.
TEST(MaterialParameterEdits_Refuses) {
    ParameterBench bench;
    REQUIRE(bench.ready);
    const MaterialParameterChange changes[] = {{.from = bench.Of("Smile"), .to = bench.Of("Grin")}};
    CHECK(bench.edits.Open(FixedId(7999)).Error() == ErrorCode::NotFound);
    CHECK(bench.edits.Open(FixedId(InstanceId)).Error() == ErrorCode::TypeMismatch);
    CHECK(bench.Change(changes).Error() == ErrorCode::NotFound);
    bench.hasGraphs = false;
    CHECK(bench.edits.Open(FixedId(GlowId)).Error() == ErrorCode::NotReady);
    CHECK(bench.Change(changes).Error() == ErrorCode::NotReady);
    bench.hasGraphs = true;
    // 두 번 열어도 같은 세션이다.
    REQUIRE(bench.edits.Open(FixedId(GlowId)) && bench.edits.Open(FixedId(GlowId)));
    CHECK(bench.graphs->SessionCount() == 1);
    CHECK(bench.edits.Change(FixedId(GlowId), changes, "Test").Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(bench.Packages().MarkReadOnly(FixedId(GlowId)));
    CHECK(bench.Change(changes).Error() == ErrorCode::PermissionDenied);
    CHECK(bench.Lists("Smile,SMILE,Wink"));
}

} // namespace material_parameter_edits_tests_file

#endif
