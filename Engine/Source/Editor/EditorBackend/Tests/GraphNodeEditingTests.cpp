#include "GraphEditingTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Documents/FieldSuggestions.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.generated.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/StructRecord.h>
#include <TestSupport/Test.h>

// 그래프 노드 대리 편집 시험이다(Docs/Design/MaterialEditor 7장 ME2a): 값 하나 → 명령 하나·undo
// 하나, 여러 노드 → undo 하나, undo·다른 길의 변경 뒤 대리 값, 거절 뒤 대리 값, 형이 섞인 노드,
// 설명과 말풍선, 읽지 못하는 속성, 세션 닫기, 끄는 동안 반영(ME2d).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace graph_node_editing_tests_file {

using namespace rocks::graph_editing_test;
using asset_fixture::EditableNodeProperties;
using asset_fixture::EditableNodeWeight;
using editor::GraphNodeEditing;
using editor::GraphNodeObject;

namespace {

// 시험이 더하는 노드다: 속성이 있는 노드 둘(Edit), 형이 다른 노드(Weight), 속성이 없는 노드(Add).
constexpr Guid EditNodeA = Id(700);
constexpr Guid EditNodeB = Id(701);
constexpr Guid WeightNode = Id(702);
constexpr Guid PlainNode = Id(703);
// 접은 그래프에 더하는 노드다.
constexpr Guid InnerEditNode = Id(704);
// 문서에 없는 노드다.
constexpr Guid AbsentNode = Id(799);
constexpr int32 StoredLevel = 3;
constexpr int32 EditedLevel = 9;
constexpr int32 OutsideLevel = 20;
constexpr int32 DefaultLevel = 1;
constexpr int32 NewNodeLevel = 6;
constexpr uint32 NewerVersion = 99;
constexpr uint32 CommentOutsideFont = 30;
constexpr StringView NodeTitle = "Edit Level";
constexpr StringView NodeNote = "Base layer";

Guid NodeMemberId(const TypeSchema& schema, StringView tool) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == tool) {
            return field.id;
        }
    }

    return Guid{};
}

// 대리 객체의 필드(member가 비면) 또는 속성 struct 멤버의 경로다.
struct NodePath {
    explicit NodePath(StringView field) noexcept {
        steps[0].fieldId = NodeMemberId(GeneratedType<GraphNodeObject>::Schema(), field);
        CHECK(steps[0].fieldId != Guid{});
    }

    NodePath(const TypeSchema& schema, StringView member) noexcept : NodePath("properties") {
        steps[1].fieldId = NodeMemberId(schema, member);
        CHECK(steps[1].fieldId != Guid{});
        count = 2;
    }

    PropertyPath View() const noexcept {
        return PropertyPath{Span<const PathStep>(steps, count)};
    }

    PathStep steps[2];
    usize count = 1;
};

FieldValue TextValue(Allocator& allocator, StringView text) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Utf8String;
    CHECK(field.string.TryAssign(text));
    return field;
}

// 편집기 모듈 타입의 등록이다. 끝날 때 뺀다(에셋 쪽 등록이 이 등록보다 먼저 빠지면 실패한다).
struct EditorTypes {
    explicit EditorTypes(AssetEnv& env) noexcept : registration(env.types, env.allocator) {
    }

    ~EditorTypes() {
        CHECK(registration.Unregister().IsOk());
    }

    ModuleRegistration registration;
};

// 노드 속성 struct를 가진 노드 종류를 더한 그래프 장면과 노드 대리 편집이다.
struct NodeScene {
    explicit NodeScene(AssetEnv& env) noexcept : editorTypes(env), scene(env) {
    }

    ~NodeScene() {
        editing = nullptr;
    }

    bool Start(AssetEnv& env) noexcept {
        if (!generated::EditorBackend::RegisterModuleTypes(editorTypes.registration) ||
            !scene.Start(env) || !scene.Seed(HeroGraphId)) {
            return false;
        }

        editType = Intern("Test.Edit");
        weightType = Intern("Test.Weight");
        if (!RegisterNode(editType, GeneratedType<EditableNodeProperties>::Id()) ||
            !RegisterNode(weightType, GeneratedType<EditableNodeWeight>::Id())) {
            return false;
        }

        document = scene.Open(HeroGraphId);
        object = scene.Representative(HeroGraphId);
        session = document != nullptr ? scene.OpenSession(*document, HeroGraphId) : nullptr;
        if (session == nullptr || !AddNodes() || !scene.History().Reset()) {
            return false;
        }

        auto made = UniquePtr<GraphNodeEditing>::TryMake(scene.allocator, scene.allocator,
                                                         *scene.graphs, *scene.graphCommands);
        if (!made) {
            return false;
        }

        editing = Move(made.Value());
        return editing->Start(document->Id(), object).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = scene.nodes.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool RegisterNode(Name type, Guid properties) noexcept {
        const PinDescriptor pins[] = {OutputPin(scene.nodes.pinValue, TestFloatType, "Value")};
        NodeTypeDescriptor descriptor;
        descriptor.type = type;
        descriptor.propertiesStruct = properties;
        descriptor.staticPins = pins;
        return scene.nodes.Register(descriptor);
    }

    // level을 담은 Edit 노드의 Record다.
    Array<uint8> Record(int32 level, Name tag = Name()) noexcept {
        EditableNodeProperties value(scene.allocator);
        value.level = level;
        value.tag = tag;
        return RecordOf(value);
    }

    // 속성 struct 값의 Record다(에셋 Registry로 쓴다 — 실패하면 빈 바이트).
    template <class T>
    Array<uint8> RecordOf(const T& value) noexcept {
        ObjectRegistry& objects = scene.set->Registry();
        auto lease = objects.Types().AcquireValueType(GeneratedType<T>::Id(), TypeKind::Struct);
        CHECK(lease);
        auto bytes = lease ? SaveStructRecord(scene.allocator, objects, objects.OwnerAccess(),
                                              lease.Value(), &value)
                           : Result<Array<uint8>>::Failure(lease.Error());
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(scene.allocator);
    }

    // 에셋 문서의 Edit 노드 속성이다(에셋 Registry로 읽는다 — 읽지 못하면 기본값).
    EditableNodeProperties Stored(Guid node) noexcept {
        return Parse(StoredBytes(node).View());
    }

    EditableNodeProperties Parse(Span<const uint8> bytes) noexcept {
        ObjectRegistry& objects = scene.set->Registry();
        EditableNodeProperties value(objects.ObjectAllocator());
        auto lease = AcquireStructRecordType(objects.Types(), bytes);
        CHECK(lease);
        CHECK(lease && LoadStructRecord(scene.allocator, objects, objects.OwnerAccess(), bytes,
                                        lease.Value(), &value));
        return value;
    }

    Array<uint8> StoredBytes(Guid node) noexcept {
        Array<uint8> bytes(scene.allocator);
        auto read = session->Read();
        CHECK(read);
        const Graph* main = read ? read.Value().View().FindGraph(SampleMain) : nullptr;
        const GraphNode* found =
            main != nullptr ? read.Value().View().FindNode(*main, node) : nullptr;
        CHECK(found != nullptr && CloneBytes(found->properties.bytes, bytes));
        return bytes;
    }

    NodeLayout StoredLayout(Guid node) noexcept {
        NodeLayout out(scene.allocator);
        auto read = session->Read();
        CHECK(read);
        for (const GraphLayout& graph : read.Value().Layout().graphs) {
            for (const NodeLayout& layout : graph.nodes) {
                if (graph.graph == SampleMain && layout.node == node) {
                    CHECK(CloneNodeLayout(layout, out));
                }
            }
        }

        CHECK(out.node == node);
        return out;
    }

    // 문서의 표본 주석이다.
    CommentBox StoredComment() noexcept {
        CommentBox out(scene.allocator);
        auto read = session->Read();
        CHECK(read);
        for (const GraphLayout& graph : read.Value().Layout().graphs) {
            for (const CommentBox& comment : graph.comments) {
                if (graph.graph == SampleMain && comment.id == SampleComment) {
                    CHECK(CloneCommentBox(comment, out));
                }
            }
        }

        CHECK(out.id == SampleComment);
        return out;
    }

    bool AddNodes() noexcept {
        GraphCommandList list(scene.allocator);
        // A는 저장된 값, B와 Weight 노드는 struct 기본값이다(속성이 있는 종류는 빈 바이트로 만들지
        // 못한다).
        GraphNode first = MakeNode(scene.nodes, EditNodeA, editType);
        first.properties.bytes = Record(StoredLevel, scene.nodes.pinA);
        GraphNode second = MakeNode(scene.nodes, EditNodeB, editType);
        second.properties.bytes = Record(DefaultLevel);
        GraphNode weight = MakeNode(scene.nodes, WeightNode, weightType);
        weight.properties.bytes = RecordOf(EditableNodeWeight{});
        return list.AddNode(SampleMain, first, MakeLayout(scene.nodes, EditNodeA, 0, 0)).IsOk() &&
               list.AddNode(SampleMain, second, MakeLayout(scene.nodes, EditNodeB, 0, 0)).IsOk() &&
               list.AddNode(SampleMain, weight, MakeLayout(scene.nodes, WeightNode, 0, 0)).IsOk() &&
               list.AddNode(SampleMain, MakeNode(scene.nodes, PlainNode, scene.nodes.typeAdd),
                            MakeLayout(scene.nodes, PlainNode, 0, 0))
                   .IsOk() &&
               Execute(list).IsSuccess();
    }

    CommandResult Execute(const GraphCommandList& list) noexcept {
        return scene.graphCommands->Execute(scene.Header(*document), object, list, "Outside");
    }

    // 다른 길(캔버스·붙여넣기)로 node의 level을 바꾼다.
    bool SetOutside(Guid node, int32 level) noexcept {
        GraphCommandList list(scene.allocator);
        return list.SetNodeProperties(SampleMain, node, Record(level).View()).IsOk() &&
               Execute(list).IsSuccess();
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = editing->Document().Id();
        header.expectedRevision = AnyRevision;
        return header;
    }

    CommandResult Set(Span<const ObjectHandle> targets, const NodePath& path,
                      const FieldValue& value, StringView title = NodeTitle) noexcept {
        return editing->Commands().SetProperty(Header(), targets, path.View(), value, nullptr,
                                               title);
    }

    CommandResult SetLevel(Span<const ObjectHandle> targets, int32 level) noexcept {
        return Set(targets, NodePath(GeneratedType<EditableNodeProperties>::Schema(), "level"),
                   Int32Value(scene.allocator, level));
    }

    // 보이는 노드의 level 끌기를 연다(결과의 transactionId로 Drag·Drop·CancelDrag를 부른다).
    CommandResult BeginDrag() noexcept {
        return editing->Commands().BeginInteractive(
            Header(), editing->Targets(),
            NodePath(GeneratedType<EditableNodeProperties>::Schema(), "level").View(), NodeTitle);
    }

    CommandHeader DragHeader(const CommandResult& begun) noexcept {
        CommandHeader header = Header();
        header.transactionId = begun.transactionId;
        return header;
    }

    // 끄는 값을 바꾸고 다음 프레임(Flush)을 지난다.
    bool Drag(const CommandResult& begun, int32 level) noexcept {
        const bool updated =
            editing->Commands()
                .UpdateInteractive(DragHeader(begun), Int32Value(scene.allocator, level))
                .IsSuccess();
        editing->Flush();
        return updated;
    }

    bool Drop(const CommandResult& begun, int32 level) noexcept {
        return editing->Commands()
            .CommitInteractive(DragHeader(begun), Int32Value(scene.allocator, level))
            .IsSuccess();
    }

    bool CancelDrag(const CommandResult& begun) noexcept {
        return editing->Commands().CancelInteractive(DragHeader(begun)).IsSuccess();
    }

    CommandResult SetDescription(Span<const ObjectHandle> targets, StringView text) noexcept {
        return Set(targets, NodePath("description"), TextValue(scene.allocator, text),
                   "Edit Description");
    }

    // index번째 대리 객체의 값을 본다.
    template <typename Look>
    void WithProxy(usize index, Look&& look) noexcept {
        REQUIRE(index < editing->Targets().Size());
        ObjectRegistry& objects = editing->Document().History().Registry();
        REQUIRE(WithBorrow<GraphNodeObject>(objects, editing->Targets()[index],
                                            [&](GraphNodeObject& proxy) noexcept {
                                                look(proxy);
                                                return true;
                                            }));
    }

    // index번째 대리 객체의 level이다(속성이 Edit struct가 아니면 -1).
    int32 ProxyLevel(usize index) noexcept {
        int32 level = -1;
        WithProxy(index, [&](GraphNodeObject& proxy) noexcept {
            const auto* value = proxy.properties.Get<EditableNodeProperties>();
            level = value != nullptr ? value->level : -1;
        });
        return level;
    }

    // 대리 Registry보다 오래 산다(먼저 선언한다).
    EditorTypes editorTypes;
    Scene scene;
    AssetDocument* document = nullptr;
    GraphEditSession* session = nullptr;
    ObjectHandle object{};
    Name editType;
    Name weightType;
    UniquePtr<GraphNodeEditing> editing;
    uint64 requests = 0;
};

} // namespace

// 노드의 값과 설명이 대리 객체에 보인다. 속성이 없는 노드는 설명만 있다.
// 문서에 없는 노드는 건너뛴다. 같은 목록을 다시 보이면 객체가 그대로다. 비우면 모두 사라진다.
TEST(GraphNodeEditing_ShowsNodes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(scene.editing->IsOpen() && scene.editing->Targets().IsEmpty());
    CHECK(scene.editing->Start(scene.document->Id(), scene.object).Error() ==
          ErrorCode::AlreadyExists);

    const Guid nodes[] = {EditNodeB, EditNodeA, AbsentNode, WeightNode, PlainNode};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    REQUIRE(scene.editing->Targets().Size() == 4);
    CHECK(scene.ProxyLevel(0) == DefaultLevel);
    CHECK(scene.ProxyLevel(1) == StoredLevel);
    scene.WithProxy(1, [&](GraphNodeObject& proxy) noexcept {
        // 에셋과 같은 Name pool이다.
        CHECK(proxy.properties.Get<EditableNodeProperties>()->tag == scene.scene.nodes.pinA);
        CHECK(proxy.description.IsEmpty());
    });
    scene.WithProxy(2, [](GraphNodeObject& proxy) noexcept {
        CHECK(proxy.properties.Get<EditableNodeWeight>() != nullptr);
    });
    scene.WithProxy(3, [](GraphNodeObject& proxy) noexcept { CHECK(proxy.properties.IsEmpty()); });

    const ObjectHandle first = scene.editing->Targets()[0];
    const Optional<editor::GraphNodePlace> place = scene.editing->FindPlace(first);
    CHECK((place && *place == editor::GraphNodePlace{SampleMain, EditNodeB}));
    CHECK(!scene.editing->FindPlace(scene.object));
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    CHECK(scene.editing->Targets()[0] == first);
    CHECK(scene.editing->Document().Contains(first));
    CHECK(!scene.editing->HasPending());

    REQUIRE(scene.editing->Show(SampleMain, {}));
    CHECK(scene.editing->Targets().IsEmpty() && !scene.editing->Document().Contains(first));
    CHECK(!scene.editing->FindPlace(first));
    // 옛 객체를 바로 회수해 struct 형의 등록을 놓는다.
    ObjectRegistry& objects = scene.editing->Document().History().Registry();
    CHECK(!objects.Resolve<GraphNodeObject>(objects.OwnerAccess(), first));
    // 보이기만 해서는 에셋이 바뀌지 않는다.
    CHECK(scene.scene.History().UndoCount() == 0);
}

// 값 하나를 고치면 문서가 바뀌고 undo 하나가 그 편집 이름으로 남는다. 자기가 쓴 변경은 다시 읽지
// 않는다(알림은 편집이 시작됐다는 하나뿐이다). undo·redo 뒤에는 다시 읽기가 미뤄지고 Flush가 대리
// 값과 문서 revision을 맞춘다.
TEST(GraphNodeEditing_EditIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    uint32 notified = 0;
    scene.editing->SetOnPending(
        GraphNodeEditing::PendingHandler::CreateLambda([&notified]() noexcept { ++notified; }));

    const uint64 before = scene.document->Revision();
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinA);
    CHECK(scene.document->Revision() > before);
    CHECK(scene.scene.History().UndoCount() == 1);
    CHECK(scene.scene.History().NextUndoTitle() == NodeTitle);
    CHECK(!scene.editing->HasPending());
    CHECK(notified == 1);

    const ObjectHandle proxy = scene.editing->Targets()[0];
    const uint64 shown = scene.editing->Document().Revision();
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    CHECK(scene.editing->HasPending());
    CHECK(notified == 2);
    CHECK(scene.ProxyLevel(0) == EditedLevel);
    scene.editing->Flush();
    CHECK(!scene.editing->HasPending());
    CHECK(scene.ProxyLevel(0) == StoredLevel);
    CHECK(scene.editing->Document().Revision() > shown);
    // 같은 객체라 Inspector 대상이 그대로다.
    CHECK(scene.editing->Targets()[0] == proxy);

    REQUIRE(scene.scene.commands.Redo(scene.scene.Header(*scene.document)).IsSuccess());
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == EditedLevel);
    // 다시 읽은 값에서 이어서 고친다.
    REQUIRE(scene.SetLevel(scene.editing->Targets(), DefaultLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == DefaultLevel);
    CHECK(scene.scene.History().UndoCount() == 2);
}

// 되돌리기 기준은 새 노드의 값이다(MED23): 기준과 같은 값은 다르지 않고, 되돌리기는 고른 멤버만
// 기준으로 바꾸며 다른 노드만 undo 하나로 쓴다. 저장 값이 struct 기본값이어도 새 노드의 값과
// 견준다.
TEST(GraphNodeEditing_ResetToNewNode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Array<uint8> defaults = scene.Record(NewNodeLevel);
    scene.scene.nodes.schema.newNodeStruct = GeneratedType<EditableNodeProperties>::Id();
    scene.scene.nodes.schema.newNodeProperties = defaults.View();
    const Guid nodes[] = {EditNodeA, EditNodeB, WeightNode};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    const TypeSchema& schema = GeneratedType<EditableNodeProperties>::Schema();
    const NodePath level(schema, "level");
    const NodePath tag(schema, "tag");
    const NodePath whole("properties");
    const NodePath description("description");
    const Span<const ObjectHandle> targets = scene.editing->Targets();
    GraphNodeEditing& editing = *scene.editing;
    CHECK(editing.Differs(targets[0], level.View()) && editing.Differs(targets[0], tag.View()));
    CHECK(editing.Differs(targets[1], level.View()) && !editing.Differs(targets[1], tag.View()));
    // 속성 전체는 한꺼번에 되돌리지 않는다. 기준을 쓰지 못하는 종류는 화살표가 없다.
    CHECK(!editing.Differs(targets[0], whole.View()));
    const NodePath weight(GeneratedType<EditableNodeWeight>::Schema(), "weight");
    CHECK(!editing.Differs(targets[2], weight.View()));

    const Span<const ObjectHandle> both = targets.Left(2);
    REQUIRE(editing.Reset(both, level.View()));
    CHECK(scene.scene.History().UndoCount() == 1);
    CHECK(scene.scene.History().NextUndoTitle() == StringView("Reset to Default"));
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel);
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinA);
    CHECK(scene.Stored(EditNodeB).level == NewNodeLevel);
    // 돌아오면 대리 값도 바뀌어 있다.
    CHECK(!editing.HasPending() && scene.ProxyLevel(0) == NewNodeLevel);
    CHECK(!editing.Differs(targets[0], level.View()) && editing.Differs(targets[0], tag.View()));

    // 모두 기준과 같으면 쓰지 않는다.
    REQUIRE(editing.Reset(both, level.View()));
    CHECK(scene.scene.History().UndoCount() == 1);

    // 설명의 기준은 빈 글이고 말풍선도 꺼진다.
    CHECK(!editing.Differs(targets[0], description.View()));
    REQUIRE(scene.SetDescription(targets.Left(1), NodeNote).IsSuccess());
    CHECK(editing.Differs(targets[0], description.View()));
    REQUIRE(editing.Reset(both, description.View()));
    CHECK(scene.StoredLayout(EditNodeA).bubble.IsEmpty());
    CHECK(!scene.StoredLayout(EditNodeA).bubbleVisible);
    CHECK(!editing.Differs(targets[0], description.View()));

    // undo 뒤에는 다시 다르다.
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    editing.Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel && editing.Differs(targets[0], level.View()));

    // 거절: 보이지 않는 객체, 다른 끌기가 열림(통지도 온다), 읽기 전용.
    uint32 rejected = 0;
    editing.SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [&rejected](StringView, const CommandResult&) noexcept { ++rejected; }));
    const ObjectHandle unknown[] = {scene.object};
    CHECK(editing.Reset(unknown, level.View()).Error() == ErrorCode::NotFound);
    const CommandResult begun = scene.scene.graphCommands->BeginInteraction(
        scene.scene.Header(*scene.document), scene.object);
    REQUIRE(begun.IsSuccess());
    CHECK(!editing.Reset(both, level.View()) && rejected == 1);
    CHECK(scene.Stored(EditNodeA).level == StoredLevel && scene.ProxyLevel(0) == StoredLevel);
    REQUIRE(scene.scene.graphCommands
                ->CancelInteraction(scene.scene.Header(*scene.document, begun.transactionId))
                .IsSuccess());
    scene.document->SetReadOnly(true);
    CHECK(editing.Reset(both, level.View()).Error() == ErrorCode::PermissionDenied);
}

// 주석 상자도 같은 길로 고친다(NodeGraph 11.4.12절 GD-V100): 값 하나 → undo 하나, 밖에서 바뀌면
// 다시 읽고, 되돌리기 기준은 새 주석의 값이다. 설명은 없고, 자리는 편집이 바꾸지 않는다.
TEST(GraphNodeEditing_Comments) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    GraphNodeEditing& editing = *scene.editing;
    const CommentBox before = scene.StoredComment();
    const Guid comments[] = {SampleComment, AbsentNode};
    REQUIRE(editing.ShowComments(SampleMain, comments));
    REQUIRE(editing.Targets().Size() == 1);
    scene.WithProxy(0, [&before](GraphNodeObject& proxy) noexcept {
        const auto* value = proxy.properties.Get<CommentBox>();
        CHECK(!proxy.hasDescription && value != nullptr &&
              value->text.View() == before.text.View());
    });

    const TypeSchema& schema = GeneratedType<CommentBox>::Schema();
    const NodePath text(schema, "text");
    const NodePath fontSize(schema, "fontSize");
    REQUIRE(
        scene.Set(editing.Targets(), text, TextValue(scene.scene.allocator, "Lights")).IsSuccess());
    CHECK(scene.StoredComment().text.View() == "Lights");
    CHECK(scene.StoredComment().position == before.position &&
          scene.StoredComment().size == before.size);
    CHECK(scene.scene.History().UndoCount() == 1 && !editing.HasPending());

    // 캔버스가 상자만 옮기면 보이는 값은 그대로라 다시 읽지 않아도 고칠 수 있고, 새 자리가 남는다.
    CommentBox dragged = scene.StoredComment();
    dragged.position = before.position + Vec2{16, 16};
    dragged.size = before.size + Vec2{32, 0};
    GraphCommandList drag(scene.scene.allocator);
    REQUIRE(drag.SetComment(SampleMain, dragged));
    REQUIRE(scene.Execute(drag).IsSuccess());
    REQUIRE(
        scene.Set(editing.Targets(), text, TextValue(scene.scene.allocator, "Lamps")).IsSuccess());
    CHECK(scene.StoredComment().text.View() == "Lamps");
    CHECK(scene.StoredComment().position == dragged.position &&
          scene.StoredComment().size == dragged.size);
    editing.Flush();

    // 캔버스가 글자 크기를 바꾸고 상자를 옮긴다.
    CommentBox outside = scene.StoredComment();
    outside.fontSize = CommentOutsideFont;
    outside.position = before.position + Vec2{64, 32};
    GraphCommandList list(scene.scene.allocator);
    REQUIRE(list.SetComment(SampleMain, outside));
    REQUIRE(scene.Execute(list).IsSuccess());
    CHECK(editing.HasPending());
    editing.Flush();
    CHECK(editing.Differs(editing.Targets()[0], fontSize.View()));
    REQUIRE(editing.Reset(editing.Targets(), fontSize.View()));
    CHECK(scene.StoredComment().fontSize == DefaultCommentFontSize);
    CHECK(scene.StoredComment().position == outside.position);
    CHECK(!editing.Differs(editing.Targets()[0], fontSize.View()));
    // 새 주석의 글은 "Comment"다.
    CHECK(editing.Differs(editing.Targets()[0], text.View()));
    REQUIRE(editing.Reset(editing.Targets(), text.View()));
    CHECK(scene.StoredComment().text.View() == NewCommentText);

    while (scene.scene.History().UndoCount() > 0) {
        REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    }

    editing.Flush();
    CHECK(scene.StoredComment().text.View() == before.text.View());
    scene.WithProxy(0, [&before](GraphNodeObject& proxy) noexcept {
        const auto* value = proxy.properties.Get<CommentBox>();
        CHECK(value != nullptr && value->text.View() == before.text.View());
    });

    // 노드로 바꾸면 설명이 다시 보인다.
    const Guid nodes[] = {EditNodeA};
    REQUIRE(editing.Show(SampleMain, nodes));
    CHECK(scene.ProxyLevel(0) == StoredLevel);
    scene.WithProxy(0, [](GraphNodeObject& proxy) noexcept { CHECK(proxy.hasDescription); });
}

// 속성만 보이면 설명 행이 없고, 같은 노드를 Show로 다시 보이면 대리 객체를 새로 만든다. 값은 같은
// 길로 고치고, 밖에서 바뀐 값을 다시 읽어도 설명은 숨은 그대로다.
TEST(GraphNodeEditing_PropertiesOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    GraphNodeEditing& editing = *scene.editing;
    const Guid nodes[] = {EditNodeA};
    REQUIRE(editing.ShowProperties(SampleMain, nodes));
    REQUIRE(editing.Targets().Size() == 1);
    scene.WithProxy(0, [&scene](GraphNodeObject& proxy) noexcept {
        CHECK(!proxy.hasDescription && proxy.nodeType == scene.editType);
    });
    REQUIRE(scene.SetLevel(editing.Targets(), StoredLevel + 1).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == StoredLevel + 1);
    REQUIRE(scene.SetOutside(EditNodeA, StoredLevel + 2));
    editing.Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel + 2);
    scene.WithProxy(0, [](GraphNodeObject& proxy) noexcept { CHECK(!proxy.hasDescription); });

    const ObjectHandle hidden = editing.Targets()[0];
    REQUIRE(editing.ShowProperties(SampleMain, nodes));
    CHECK(editing.Targets()[0] == hidden);
    REQUIRE(editing.Show(SampleMain, nodes));
    REQUIRE(editing.Targets().Size() == 1);
    CHECK(!(editing.Targets()[0] == hidden));
    scene.WithProxy(0, [](GraphNodeObject& proxy) noexcept { CHECK(proxy.hasDescription); });
}

// 같은 id로 다른 종류의 노드를 다시 만들면(속성 struct와 바이트는 같다) 대리 객체의 종류도 바뀌고
// TypeRevision이 는다. 값만 바뀌면 그대로다. undo도 같다.
TEST(GraphNodeEditing_TypeChanges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Name other = scene.Intern("Test.EditOther");
    REQUIRE(scene.RegisterNode(other, GeneratedType<EditableNodeProperties>::Id()));
    GraphNodeEditing& editing = *scene.editing;
    const Guid nodes[] = {EditNodeA};
    REQUIRE(editing.Show(SampleMain, nodes));
    REQUIRE(editing.Targets().Size() == 1);
    const uint32 before = editing.TypeRevision();
    REQUIRE(scene.SetOutside(EditNodeA, StoredLevel + 1));
    editing.Flush();
    CHECK(editing.TypeRevision() == before);

    GraphCommandList list(scene.scene.allocator);
    GraphNode replaced = MakeNode(scene.scene.nodes, EditNodeA, other);
    replaced.properties.bytes = scene.Record(StoredLevel + 1);
    REQUIRE(list.RemoveNodes(SampleMain, nodes));
    REQUIRE(list.AddNode(SampleMain, replaced, MakeLayout(scene.scene.nodes, EditNodeA, 0, 0)));
    REQUIRE(scene.Execute(list).IsSuccess());
    CHECK(editing.HasPending());
    editing.Flush();
    REQUIRE(editing.Targets().Size() == 1);
    CHECK(editing.TypeRevision() == before + 1);
    scene.WithProxy(0,
                    [other](GraphNodeObject& proxy) noexcept { CHECK(proxy.nodeType == other); });

    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    editing.Flush();
    CHECK(editing.TypeRevision() == before + 2);
    scene.WithProxy(
        0, [&scene](GraphNodeObject& proxy) noexcept { CHECK(proxy.nodeType == scene.editType); });
}

// 노드마다 따로 정하는 필드(파라미터 이름 등)는 새 노드의 값이라는 기준이 없어 다르다고 하지 않고
// 되돌리지도 않는다. 같은 종류의 다른 필드는 그대로 견준다. 다시 읽어도(undo) 기준이 남는다.
TEST(GraphNodeEditing_IdentityHasNoReset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Array<uint8> defaults = scene.Record(NewNodeLevel);
    const StringView identity[] = {"tag"};
    scene.scene.nodes.schema.newNodeStruct = GeneratedType<EditableNodeProperties>::Id();
    scene.scene.nodes.schema.newNodeProperties = defaults.View();
    scene.scene.nodes.schema.identityFields = identity;
    const Guid nodes[] = {EditNodeA, EditNodeB};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    const TypeSchema& schema = GeneratedType<EditableNodeProperties>::Schema();
    const NodePath level(schema, "level");
    const NodePath tag(schema, "tag");
    GraphNodeEditing& editing = *scene.editing;
    for (const ObjectHandle target : editing.Targets()) {
        CHECK(editing.Differs(target, level.View()) && !editing.Differs(target, tag.View()));
    }

    REQUIRE(editing.Reset(editing.Targets(), tag.View()));
    CHECK(scene.scene.History().UndoCount() == 0);
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinA);

    REQUIRE(editing.Reset(editing.Targets(), level.View()));
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel);
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinA);
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    editing.Flush();
    CHECK(editing.Differs(editing.Targets()[0], level.View()) &&
          !editing.Differs(editing.Targets()[0], tag.View()));
}

// 대리 값을 끄는 동안은 되돌리지 않는다(Busy). 끌기가 끝나면 된다.
TEST(GraphNodeEditing_ResetWaitsForDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Array<uint8> defaults = scene.Record(NewNodeLevel);
    scene.scene.nodes.schema.newNodeStruct = GeneratedType<EditableNodeProperties>::Id();
    scene.scene.nodes.schema.newNodeProperties = defaults.View();
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    const NodePath level(GeneratedType<EditableNodeProperties>::Schema(), "level");
    GraphNodeEditing& editing = *scene.editing;

    const CommandResult begun =
        editing.Commands().BeginInteractive(scene.Header(), editing.Targets(), level.View());
    REQUIRE(begun.IsSuccess());
    CHECK(editing.Reset(editing.Targets(), level.View()).Error() == ErrorCode::Busy);
    CHECK(scene.Stored(EditNodeA).level == StoredLevel && scene.ProxyLevel(0) == StoredLevel);

    CommandHeader cancel = scene.Header();
    cancel.transactionId = begun.transactionId;
    REQUIRE(editing.Commands().CancelInteractive(cancel).IsSuccess());
    REQUIRE(editing.Reset(editing.Targets(), level.View()));
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel);
}

// 여러 노드를 한 번에 고쳐도 undo 하나다. 이미 그 값인 노드는 쓰지 않는다(바이트가 그대로다).
TEST(GraphNodeEditing_ManyNodesOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA, EditNodeB};
    REQUIRE(scene.editing->Show(SampleMain, nodes));

    REQUIRE(scene.SetLevel(scene.editing->Targets(), DefaultLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == DefaultLevel);
    CHECK(SameBytes(scene.StoredBytes(EditNodeB), scene.Record(DefaultLevel)));
    CHECK(scene.scene.History().UndoCount() == 1);

    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.Stored(EditNodeB).level == EditedLevel);
    CHECK(scene.scene.History().UndoCount() == 2);

    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == DefaultLevel);
    CHECK(SameBytes(scene.StoredBytes(EditNodeB), scene.Record(DefaultLevel)));
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == DefaultLevel && scene.ProxyLevel(1) == DefaultLevel);
}

// 설명은 배치의 말풍선 글이다. 빈 설명을 채우면 말풍선이 켜지고 비우면 꺼진다. 형이 섞인 노드도
// 함께 고친다. 노드 자리는 그대로다.
TEST(GraphNodeEditing_Description) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    GraphCommandList move(scene.scene.allocator);
    REQUIRE(
        move.SetLayout(SampleMain, PlainNode, MakeLayout(scene.scene.nodes, PlainNode, 30, 40)));
    REQUIRE(scene.Execute(move).IsSuccess());
    const Guid nodes[] = {EditNodeA, PlainNode};
    REQUIRE(scene.editing->Show(SampleMain, nodes));

    const Array<uint8> properties = scene.StoredBytes(EditNodeA);
    REQUIRE(scene.SetDescription(scene.editing->Targets(), NodeNote).IsSuccess());
    for (const Guid node : nodes) {
        const NodeLayout layout = scene.StoredLayout(node);
        CHECK(layout.bubble.View() == NodeNote && layout.bubbleVisible);
    }

    CHECK(scene.StoredLayout(PlainNode).position == Vec2(30, 40));
    CHECK(SameBytes(scene.StoredBytes(EditNodeA), properties));
    CHECK(scene.scene.History().UndoCount() == 2);

    const ObjectHandle second[] = {scene.editing->Targets()[1]};
    REQUIRE(scene.SetDescription(second, "").IsSuccess());
    CHECK(!scene.StoredLayout(PlainNode).bubbleVisible);
    CHECK(scene.StoredLayout(EditNodeA).bubbleVisible);

    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    scene.editing->Flush();
    scene.WithProxy(
        1, [](GraphNodeObject& proxy) noexcept { CHECK(proxy.description.View() == NodeNote); });
}

// 다른 길로 바뀐 노드는 다시 읽는다. 다시 읽기 전에 고치면 문서가 이기고 그 편집은 버린다. 보이지
// 않는 노드의 변경과 자리만 바뀐 변경은 대리 값과 문서 revision을 건드리지 않는다.
TEST(GraphNodeEditing_OutsideChangeWins) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));

    REQUIRE(scene.SetOutside(EditNodeB, OutsideLevel));
    CHECK(!scene.editing->HasPending());

    GraphCommandList move(scene.scene.allocator);
    REQUIRE(move.SetLayout(SampleMain, EditNodeA, MakeLayout(scene.scene.nodes, EditNodeA, 7, 7)));
    REQUIRE(scene.Execute(move).IsSuccess());
    const uint64 shown = scene.editing->Document().Revision();
    scene.editing->Flush();
    CHECK(!scene.editing->HasPending() && scene.editing->Document().Revision() == shown);

    REQUIRE(scene.SetOutside(EditNodeA, OutsideLevel));
    CHECK(scene.editing->HasPending());
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == OutsideLevel);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == OutsideLevel);
}

// 문서가 거절하면(다른 끌기가 열림) 통지가 오고 Flush가 대리 값을 문서 값으로 되돌린다. 다음 편집은
// 된다. 담긴 형 바꾸기도 되돌린다. 읽기 전용 문서는 대리 편집 자체를 거절한다.
TEST(GraphNodeEditing_RejectedEditReverts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    uint32 rejected = 0;
    CommandIssue issue = CommandIssue::None;
    StringView expected = NodeTitle;
    scene.editing->SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [&rejected, &issue, &expected](StringView title, const CommandResult& result) noexcept {
            CHECK(title == expected);
            issue = result.issue;
            ++rejected;
        }));

    const CommandResult begun = scene.scene.graphCommands->BeginInteraction(
        scene.scene.Header(*scene.document), scene.object);
    REQUIRE(begun.IsSuccess());
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(rejected == 1 && issue == CommandIssue::Busy);
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    CHECK(scene.ProxyLevel(0) == EditedLevel && scene.editing->HasPending());
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel);
    REQUIRE(scene.scene.graphCommands
                ->CancelInteraction(scene.scene.Header(*scene.document, begun.transactionId))
                .IsSuccess());
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel && rejected == 1);

    // 문서에 쓸 수 없는 편집도 되돌아가고 통지가 온다.
    const uint32 undoCount = static_cast<uint32>(scene.scene.History().UndoCount());
    expected = "Set Struct";
    REQUIRE(scene.editing->Commands()
                .SetInstancedType(scene.Header(), scene.editing->Targets(),
                                  NodePath("properties").View(),
                                  GeneratedType<EditableNodeWeight>::Id())
                .IsSuccess());
    CHECK(scene.scene.History().UndoCount() == undoCount && rejected == 2);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == EditedLevel);

    scene.document->SetReadOnly(true);
    CHECK(scene.editing->Document().IsReadOnly());
    CHECK(RejectedIssue(scene.SetLevel(scene.editing->Targets(), DefaultLevel)) ==
          CommandIssue::ReadOnly);
    CHECK(scene.ProxyLevel(0) == EditedLevel);
}

// 속성 처리기(GD-V110): 고친 값에 맞춰 다른 값과 간선을 같은 undo에서 바꾸고 대리 값도 따라온다.
// 되돌리기(Reset)도 지난다. 처리기가 실패하면 문서는 그대로이고 통지가 온다. 끄는 동안 고치려 하면
// 놓을 때 한 번에 쓴다. 설명을 고쳐도 부른다.
TEST(GraphNodeEditing_PropertyChangeHandler) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const GraphEdge edge =
        MakeEdge(EditNodeA, scene.scene.nodes.pinValue, PlainNode, scene.scene.nodes.pinA);
    GraphCommandList wire(scene.scene.allocator);
    REQUIRE(wire.Connect(SampleMain, edge));
    REQUIRE(scene.Execute(wire).IsSuccess());
    REQUIRE(scene.scene.History().Reset());
    const auto wired = [&scene]() noexcept {
        auto read = scene.session->Read();
        const Graph* graph = read ? read.Value().View().FindGraph(SampleMain) : nullptr;
        return graph != nullptr && !read.Value().View().EdgesInto(*graph, PlainNode).IsEmpty();
    };
    REQUIRE(wired());

    // 되돌리기의 기준이다.
    const Array<uint8> defaults = scene.Record(DefaultLevel);
    scene.scene.nodes.schema.newNodeStruct = GeneratedType<EditableNodeProperties>::Id();
    scene.scene.nodes.schema.newNodeProperties = defaults.View();
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    struct Handler {
        NodeScene& scene;
        GraphEdge edge;
        uint32 calls = 0;
        uint32 rejected = 0;
        ErrorCode error = ErrorCode::None;
        bool fail = false;
        bool cut = true;
    } handler{scene, edge};
    scene.editing->SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [&handler](StringView, const CommandResult& result) noexcept {
            handler.error = result.error;
            ++handler.rejected;
        }));
    scene.editing->SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [&handler](editor::GraphNodePropertyChange& change) noexcept -> Result<void> {
            ++handler.calls;
            // 설명만 고치면 속성은 비어 있다.
            CHECK(change.nodes.Size() + change.descriptions.Size() == 1);
            if (change.nodes.IsEmpty()) {
                return Result<void>::Success();
            }

            CHECK(change.nodes[0].place ==
                  (editor::GraphNodePlace{.graph = SampleMain, .node = EditNodeA}));
            if (handler.fail) {
                return Result<void>::Failure(ErrorCode::DependencyFailed);
            }

            // 어떤 값이든 NewNodeLevel로 바꾼다.
            change.nodes[0].properties = handler.scene.Record(NewNodeLevel);
            return handler.cut ? change.before.Disconnect(SampleMain, handler.edge)
                               : Result<void>::Success();
        }));

    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(handler.calls == 1 && handler.rejected == 0);
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel && !wired());
    CHECK(scene.scene.History().UndoCount() == 1);
    CHECK(scene.editing->HasPending());
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == NewNodeLevel);
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    scene.editing->Flush();
    CHECK(scene.Stored(EditNodeA).level == StoredLevel && wired());
    CHECK(scene.ProxyLevel(0) == StoredLevel);

    // 끄는 동안에는 쓰지 않고 놓을 때 한 번에 쓴다.
    const CommandResult begun = scene.BeginDrag();
    REQUIRE(begun.IsSuccess() && scene.Drag(begun, EditedLevel));
    CHECK(scene.Stored(EditNodeA).level == StoredLevel && wired());
    REQUIRE(scene.Drop(begun, EditedLevel));
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel && !wired());
    CHECK(scene.scene.History().UndoCount() == 1 && handler.rejected == 0);
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    scene.editing->Flush();

    // 설명도 처리기를 지난다.
    const uint32 before = handler.calls;
    REQUIRE(scene.SetDescription(scene.editing->Targets(), NodeNote).IsSuccess());
    CHECK(handler.calls == before + 1);

    // 실패하면 문서와 간선은 그대로이고 대리 값이 돌아온다.
    handler.fail = true;
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(handler.rejected == 1 && handler.error == ErrorCode::DependencyFailed && wired());
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel);

    // 되돌리기도 처리기를 지난다.
    const NodePath level(GeneratedType<EditableNodeProperties>::Schema(), "level");
    CHECK(!scene.editing->Reset(scene.editing->Targets(), level.View()));
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    handler.fail = false;
    handler.cut = false;
    REQUIRE(scene.editing->Reset(scene.editing->Targets(), level.View()));
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel);
    CHECK(scene.ProxyLevel(0) == NewNodeLevel);
}

// 여러 그래프의 노드를 함께 보이고, 한 번에 고치면 undo 하나로 두 그래프에 쓴다.
TEST(GraphNodeEditing_ManyGraphs) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    GraphNode inner = MakeNode(scene.scene.nodes, InnerEditNode, scene.editType);
    inner.properties.bytes = scene.Record(OutsideLevel);
    GraphCommandList list(scene.scene.allocator);
    REQUIRE(
        list.AddNode(SampleCollapsed, inner, MakeLayout(scene.scene.nodes, InnerEditNode, 0, 0)));
    REQUIRE(scene.Execute(list).IsSuccess());
    REQUIRE(scene.scene.History().Reset());

    const editor::GraphNodePlace places[] = {{.graph = SampleCollapsed, .node = InnerEditNode},
                                             {.graph = SampleMain, .node = EditNodeA},
                                             {.graph = SampleCollapsed, .node = EditNodeB}};
    REQUIRE(scene.editing->ShowNodes(places));
    // 다른 그래프에서 찾은 노드는 없는 노드다.
    REQUIRE(scene.editing->Targets().Size() == 2);
    CHECK(scene.ProxyLevel(0) == OutsideLevel && scene.ProxyLevel(1) == StoredLevel);
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.scene.History().UndoCount() == 1);
    const auto innerLevel = [&scene]() noexcept {
        auto read = scene.session->Read();
        const Graph* graph = read ? read.Value().View().FindGraph(SampleCollapsed) : nullptr;
        const GraphNode* node =
            graph != nullptr ? read.Value().View().FindNode(*graph, InnerEditNode) : nullptr;
        return node != nullptr ? scene.Parse(node->properties.bytes.View()).level : -1;
    };
    CHECK(innerLevel() == EditedLevel);
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    CHECK(innerLevel() == OutsideLevel);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == OutsideLevel && scene.ProxyLevel(1) == StoredLevel);
}

// 처리기가 더한 노드와 설명도 같은 undo에 든다. 더한 노드가 보이는 노드면 대리 값도 따라온다. 끄는
// 동안에도 함께 바뀐다.
TEST(GraphNodeEditing_HandlerAddsNodes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA, EditNodeB};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    // A를 고치면 B에도 같은 속성과 설명을 쓴다.
    scene.editing->SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [&scene](editor::GraphNodePropertyChange& change) noexcept -> Result<void> {
            const editor::GraphNodePlace target{.graph = SampleMain, .node = EditNodeB};
            if (!change.nodes.IsEmpty()) {
                editor::GraphNodePropertyEdit edit(scene.scene.allocator);
                edit.place = target;
                CHECK(CloneBytes(change.nodes[0].properties, edit.properties));
                return change.nodes.TryPushBack(Move(edit));
            }

            editor::GraphNodeDescriptionEdit edit(scene.scene.allocator);
            edit.place = target;
            CHECK(edit.description.TryAssign(change.descriptions[0].description.View()));
            return change.descriptions.TryPushBack(Move(edit));
        }));

    const Span<const ObjectHandle> first = scene.editing->Targets().Left(1);
    REQUIRE(scene.SetLevel(first, EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.Stored(EditNodeB).level == EditedLevel);
    CHECK(scene.scene.History().UndoCount() == 1);
    CHECK(scene.editing->HasPending());
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(1) == EditedLevel);

    REQUIRE(scene.SetDescription(scene.editing->Targets().Left(1), NodeNote).IsSuccess());
    CHECK(scene.StoredLayout(EditNodeB).bubble.View() == NodeNote);
    CHECK(scene.scene.History().UndoCount() == 2);
    scene.editing->Flush();

    const CommandResult begun = scene.editing->Commands().BeginInteractive(
        scene.Header(), scene.editing->Targets().Left(1),
        NodePath(GeneratedType<EditableNodeProperties>::Schema(), "level").View(), NodeTitle);
    REQUIRE(begun.IsSuccess() && scene.Drag(begun, OutsideLevel));
    CHECK(scene.Stored(EditNodeA).level == OutsideLevel);
    CHECK(scene.Stored(EditNodeB).level == OutsideLevel);
    REQUIRE(scene.CancelDrag(begun));
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.Stored(EditNodeB).level == EditedLevel);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(1) == EditedLevel);
}

// 처리기가 고쳐 쓴 뒤 다시 읽기 전에 온 편집은 바뀐 필드만 문서 값에 얹는다. 처리기가 채운 값이
// 대리 객체의 옛 값으로 돌아가지 않는다.
TEST(GraphNodeEditing_EditBeforeReloadKeepsAdjusted) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    // level이 바뀌면 tag를 맞춘다(함수를 바꾸면 핀을 다시 읽는 처리기처럼).
    scene.editing->SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [&scene](editor::GraphNodePropertyChange& change) noexcept -> Result<void> {
            const Graph* graph = change.view.FindGraph(change.nodes[0].place.graph);
            const GraphNode* node = change.view.FindNode(*graph, change.nodes[0].place.node);
            const EditableNodeProperties before = scene.Parse(node->properties.bytes.View());
            EditableNodeProperties after = scene.Parse(change.nodes[0].properties.View());
            if (before.level != after.level) {
                after.tag = scene.scene.nodes.pinB;
                change.nodes[0].properties = scene.RecordOf(after);
            }

            return Result<void>::Success();
        }));

    const NodePath label(GeneratedType<EditableNodeProperties>::Schema(), "label");
    REQUIRE(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinA);
    REQUIRE(scene.SetLevel(scene.editing->Targets(), EditedLevel).IsSuccess());
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinB);
    REQUIRE(scene.Set(scene.editing->Targets(), label, TextValue(scene.scene.allocator, NodeNote))
                .IsSuccess());
    const EditableNodeProperties both = scene.Stored(EditNodeA);
    CHECK(both.level == EditedLevel && both.tag == scene.scene.nodes.pinB);
    CHECK(both.label.View() == NodeNote);
    CHECK(scene.scene.History().UndoCount() == 2);

    // 다시 읽은 뒤에도 같다.
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == EditedLevel && !scene.editing->HasPending());
    REQUIRE(scene.Set(scene.editing->Targets(), label, TextValue(scene.scene.allocator, NodeTitle))
                .IsSuccess());
    CHECK(scene.Stored(EditNodeA).tag == scene.scene.nodes.pinB);
    CHECK(scene.Stored(EditNodeA).label.View() == NodeTitle);
}

// 끄는 동안 프레임마다 문서가 따라 바뀌고(기록 없음) 놓으면 undo 하나가 끌기 이름으로 남는다. 여러
// 노드도 하나다. undo 하나가 끌기 전 값으로 돌린다. 끌기 시작을 알려 부른 쪽이 Flush를 예약한다.
TEST(GraphNodeEditing_DragFollows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA, EditNodeB};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    uint32 notified = 0;
    scene.editing->SetOnPending(
        GraphNodeEditing::PendingHandler::CreateLambda([&notified]() noexcept { ++notified; }));
    CHECK(!scene.editing->HasPending());

    const CommandResult begun = scene.BeginDrag();
    REQUIRE(begun.IsSuccess());
    CHECK(notified == 1 && scene.editing->HasPending());
    // 값이 바뀌기 전에는 문서를 잡지 않는다.
    scene.editing->Flush();
    CHECK(!scene.scene.graphCommands->InteractionOpen());

    REQUIRE(scene.Drag(begun, EditedLevel));
    CHECK(scene.scene.graphCommands->InteractionOpen());
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);
    CHECK(scene.Stored(EditNodeB).level == EditedLevel);
    REQUIRE(scene.Drag(begun, OutsideLevel));
    CHECK(scene.Stored(EditNodeA).level == OutsideLevel);
    CHECK(scene.scene.History().UndoCount() == 0);

    REQUIRE(scene.Drop(begun, NewNodeLevel));
    CHECK(!scene.scene.graphCommands->InteractionOpen() && !scene.editing->HasPending());
    CHECK(scene.Stored(EditNodeA).level == NewNodeLevel);
    CHECK(scene.Stored(EditNodeB).level == NewNodeLevel);
    REQUIRE(scene.scene.History().UndoCount() == 1);
    CHECK(scene.scene.History().NextUndoTitle() == NodeTitle);

    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    CHECK(SameBytes(scene.StoredBytes(EditNodeB), scene.Record(DefaultLevel)));
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel && scene.ProxyLevel(1) == DefaultLevel);
}

// 끌기를 취소하면 문서도 끌기 전 바이트로 돌아가고 기록이 남지 않는다. 다음 끌기는 그대로 된다.
TEST(GraphNodeEditing_DragCancelRestores) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA, EditNodeB};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    const Array<uint8> before = scene.StoredBytes(EditNodeA);

    const CommandResult first = scene.BeginDrag();
    REQUIRE(first.IsSuccess() && scene.Drag(first, EditedLevel));
    REQUIRE(scene.CancelDrag(first));
    CHECK(!scene.scene.graphCommands->InteractionOpen());
    CHECK(SameBytes(scene.StoredBytes(EditNodeA), before));
    CHECK(SameBytes(scene.StoredBytes(EditNodeB), scene.Record(DefaultLevel)));
    CHECK(scene.scene.History().UndoCount() == 0);
    scene.editing->Flush();
    CHECK(!scene.editing->HasPending());
    CHECK(scene.ProxyLevel(0) == StoredLevel && scene.ProxyLevel(1) == DefaultLevel);

    const CommandResult second = scene.BeginDrag();
    REQUIRE(second.IsSuccess() && scene.Drag(second, OutsideLevel));
    // 마지막으로 반영한 값 그대로 놓아도 undo 하나가 남는다.
    REQUIRE(scene.Drop(second, OutsideLevel));
    CHECK(!scene.scene.graphCommands->InteractionOpen());
    CHECK(scene.Stored(EditNodeA).level == OutsideLevel);
    CHECK(scene.scene.History().UndoCount() == 1);
    REQUIRE(scene.scene.commands.Undo(scene.scene.Header(*scene.document)).IsSuccess());
    CHECK(SameBytes(scene.StoredBytes(EditNodeA), before));
}

// 다른 쪽이 문서를 끄는 중이면 끄는 동안에는 쓰지 않고 알리지도 않는다. 놓을 때 그쪽이 끝났으면 한
// 번에 쓰고, 아직이면 거절을 알리고 대리 값을 되돌린다.
TEST(GraphNodeEditing_DragWaitsForOtherDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    uint32 rejected = 0;
    scene.editing->SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [&rejected](StringView, const CommandResult&) noexcept { ++rejected; }));
    const auto beginOther = [&scene]() noexcept {
        return scene.scene.graphCommands->BeginInteraction(scene.scene.Header(*scene.document),
                                                           scene.object);
    };
    const auto cancelOther = [&scene](const CommandResult& other) noexcept {
        return scene.scene.graphCommands
            ->CancelInteraction(scene.scene.Header(*scene.document, other.transactionId))
            .IsSuccess();
    };

    const CommandResult other = beginOther();
    const CommandResult first = scene.BeginDrag();
    REQUIRE(other.IsSuccess() && first.IsSuccess() && scene.Drag(first, EditedLevel));
    CHECK(scene.Stored(EditNodeA).level == StoredLevel && rejected == 0);
    REQUIRE(cancelOther(other));
    REQUIRE(scene.Drop(first, EditedLevel));
    CHECK(scene.Stored(EditNodeA).level == EditedLevel && rejected == 0);
    CHECK(scene.scene.History().UndoCount() == 1);

    const CommandResult again = beginOther();
    const CommandResult second = scene.BeginDrag();
    REQUIRE(again.IsSuccess() && second.IsSuccess() && scene.Drag(second, OutsideLevel));
    REQUIRE(scene.Drop(second, OutsideLevel));
    CHECK(rejected == 1 && scene.Stored(EditNodeA).level == EditedLevel);
    // 다른 쪽 bracket은 건드리지 않는다.
    CHECK(scene.scene.graphCommands->InteractionOpen());
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == EditedLevel);
    REQUIRE(cancelOther(again));
}

// 문서를 닫는 쪽이 bracket을 취소하면 다시 열지 않는다. 놓은 값은 버리고 문서 값을 보인다.
TEST(GraphNodeEditing_DragCanceledOutside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));

    const CommandResult begun = scene.BeginDrag();
    REQUIRE(begun.IsSuccess() && scene.Drag(begun, EditedLevel));
    auto canceled = scene.scene.graphCommands->CancelDocumentInteractions(scene.document->Id());
    REQUIRE(canceled && canceled.Value() == 1);
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    REQUIRE(scene.Drag(begun, OutsideLevel));
    CHECK(!scene.scene.graphCommands->InteractionOpen());
    REQUIRE(scene.Drop(begun, OutsideLevel));
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    CHECK(scene.scene.History().UndoCount() == 0);
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == StoredLevel);
}

// 끄는 중에 편집기 창이 사라지면 문서는 끌기 전 값이고 bracket이 남지 않는다.
TEST(GraphNodeEditing_DragEndsWithEditor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    const CommandResult begun = scene.BeginDrag();
    REQUIRE(begun.IsSuccess() && scene.Drag(begun, EditedLevel));
    CHECK(scene.Stored(EditNodeA).level == EditedLevel);

    scene.editing = nullptr;
    CHECK(!scene.scene.graphCommands->InteractionOpen());
    CHECK(scene.Stored(EditNodeA).level == StoredLevel);
    CHECK(scene.scene.History().UndoCount() == 0);
}

// 읽지 못하는 속성은 비어 보이고, 설명을 고쳐도 그 바이트는 그대로다. 문서가 다시 읽을 수 있는
// 값이 되면 속성이 돌아온다.
TEST(GraphNodeEditing_UnreadableProperties) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    // 이 빌드가 모르는 새 버전의 Record다.
    Array<uint8> newer(scene.scene.allocator);
    REQUIRE(FillRecord(newer, GeneratedType<EditableNodeProperties>::Id(), NewerVersion, 5));
    GraphCommandList list(scene.scene.allocator);
    REQUIRE(list.SetNodeProperties(SampleMain, EditNodeA, newer.View()));
    REQUIRE(scene.Execute(list).IsSuccess());
    const Guid nodes[] = {EditNodeA};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    scene.WithProxy(0, [](GraphNodeObject& proxy) noexcept { CHECK(proxy.properties.IsEmpty()); });
    REQUIRE(scene.SetDescription(scene.editing->Targets(), NodeNote).IsSuccess());
    CHECK(SameBytes(scene.StoredBytes(EditNodeA), newer));
    CHECK(scene.StoredLayout(EditNodeA).bubble.View() == NodeNote);

    REQUIRE(scene.SetOutside(EditNodeA, OutsideLevel));
    scene.editing->Flush();
    CHECK(scene.ProxyLevel(0) == OutsideLevel);
}

// 패키지가 닫히면 대리 객체가 사라지고 닫힌 상태가 된다. 그 뒤의 호출은 안전하다.
TEST(GraphNodeEditing_SessionCloses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    const Guid nodes[] = {EditNodeA, WeightNode};
    REQUIRE(scene.editing->Show(SampleMain, nodes));
    REQUIRE(scene.SetOutside(EditNodeA, OutsideLevel));
    CHECK(scene.editing->HasPending());

    REQUIRE(scene.scene.editing->ClosePackage(FixedId(HeroGraphId), true));
    CHECK(!scene.editing->IsOpen() && !scene.editing->HasPending());
    CHECK(scene.editing->Targets().IsEmpty());
    CHECK(scene.editing->Document().IsReadOnly());
    CHECK(scene.editing->Show(SampleMain, nodes).Error() == ErrorCode::NotReady);
    scene.editing->Flush();
}

// 노드 필드의 제안은 대리 문서가 준다. 시작하기 전에 걸어도 되고 뗄 수 있다.
TEST(GraphNodeEditing_Suggestions) {
    struct NoSuggestions final : editor::FieldSuggestions {
        bool Offers(const Guid&) const noexcept override {
            return false;
        }

        Result<void> List(const Guid&, Array<String>&) const noexcept override {
            return Result<void>::Success();
        }
    };

    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(scene.editing->Document().Suggestions() == nullptr);
    const NoSuggestions first;
    scene.editing->SetSuggestions(&first);
    CHECK(scene.editing->Document().Suggestions() == &first);
    scene.editing->SetSuggestions(nullptr);
    CHECK(scene.editing->Document().Suggestions() == nullptr);

    GraphNodeEditing early(scene.scene.allocator, *scene.scene.graphs, *scene.scene.graphCommands);
    early.SetSuggestions(&first);
    REQUIRE(early.Start(scene.document->Id(), scene.object));
    CHECK(early.Document().Suggestions() == &first);
}

// 없는 세션에는 잇지 않는다.
TEST(GraphNodeEditing_StartNeedsSession) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NodeScene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* other = scene.scene.Open(OtherGraphId);
    REQUIRE(other != nullptr);
    GraphNodeEditing editing(scene.scene.allocator, *scene.scene.graphs,
                             *scene.scene.graphCommands);
    CHECK(editing.Start(other->Id(), scene.scene.Representative(OtherGraphId)).Error() ==
          ErrorCode::NotFound);
    CHECK(!editing.IsOpen() && editing.Targets().IsEmpty());
}

} // namespace graph_node_editing_tests_file

#endif
