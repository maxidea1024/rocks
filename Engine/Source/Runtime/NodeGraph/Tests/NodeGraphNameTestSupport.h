#pragma once

#include "NodeGraphMutatorTestSupport.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/GraphSchema.h>

// 사람이 이름을 붙이는 노드의 시험 도우미다(Docs/Design/NodeGraph 11.4.21절). 시험 도메인에 더한다:
//   Test.Named     출력 Result(Float). 속성에 이름이 있고 그것이 제목이다. 그래프를 함께 만든다.
//   Test.NameUser  출력 Result(Float). 속성에 Test.Named의 이름을 적는다. 고칠 수 있는 이름은 없다.
// 이름은 같은 그래프의 Test.Named와 겹치지 않고, '/'가 없고, "Reserved"가 아니고, 16바이트까지다.
namespace rocks::nodegraph_test {

inline constexpr uint32 NamedRole = 11;
inline constexpr OwnedGraphRole NamedOwnedGraphs[] = {{NamedRole, "Body", true}};
inline constexpr Guid TestNameStruct{0x544553544e414d45ull, 6};
inline constexpr Guid TestNameField{0x54455354u, 0x4e414d45u};
inline constexpr usize MaxTestNameBytes = 16;
inline constexpr StringView ReservedTestName = "Reserved";
inline constexpr StringView InvalidTestNameLetter = "/";

// 표본에 더하는 것의 id다.
inline constexpr Guid NamedAlpha = Id(300);
inline constexpr Guid NamedBeta = Id(301);
inline constexpr Guid NameUserOfAlpha = Id(302);
inline constexpr Guid NamedAlphaGraph = Id(303);
inline constexpr Guid NamedBetaGraph = Id(304);

inline Result<void> WriteNameRecord(StringView name, Array<uint8>& out) noexcept {
    ArchiveWriter writer(out.GetAllocator());
    auto record = RecordWriter::Begin(writer, TestNameStruct, 1);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (!record.Value().BeginField(TestNameField) || !writer.WriteString(name) ||
        !record.Value().EndField(WireType::String) || !record.Value().End()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Array<uint8> bytes = writer.TakeBytes();
    out.Clear();
    return out.TryAppend(bytes.View());
}

// 속성에 적힌 이름이다. 읽지 못하면 비어 있다. bytes를 가리킨다.
inline StringView ReadNameRecord(Allocator& allocator, Span<const uint8> bytes) noexcept {
    auto record = RecordReader::Open(allocator, bytes, TestNameStruct, 1, 1);
    if (!record) {
        return StringView();
    }

    auto field = record.Value().Find(TestNameField);
    if (!field) {
        return StringView();
    }

    auto value = record.Value().OpenValue(field.Value());
    if (!value) {
        return StringView();
    }

    auto name = value.Value().ReadStringView();
    return name ? name.Value() : StringView();
}

// 이름의 도메인 규칙이다. TestSchema::extension에 둔다.
class NameSchema final : public GraphSchema {
public:
    explicit NameSchema(TestEnv& env) noexcept : env_(env) {
    }

    Name Domain() const noexcept override {
        return env_.domain;
    }

    const PinTypeTable& PinTypes() const noexcept override {
        return env_.schema.table;
    }

    Result<void> DescribeNodeTitle(const GraphReadView& view, const GraphNode& node,
                                   Allocator& allocator,
                                   GraphNodeTitle& out) const noexcept override {
        static_cast<void>(view);
        out.Clear();
        return node.type == named
                   ? out.name.TryAssign(ReadNameRecord(allocator, node.properties.bytes.View()))
                   : Result<void>::Success();
    }

    Result<void> WriteNewNodeProperties(const GraphReadView& view, const NodeTypeDescriptor& type,
                                        GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override {
        if (type.type != named) {
            return GraphSchema::WriteNewNodeProperties(view, type, ids, allocator, out);
        }

        return WriteNameRecord("New", out);
    }

    Result<bool> ReadNodeName(const GraphReadView& view, const GraphNode& node,
                              Allocator& allocator, String& out) const noexcept override {
        static_cast<void>(view);
        if (node.type != named) {
            return Result<bool>::Success(false);
        }

        auto copied = out.TryAssign(ReadNameRecord(allocator, node.properties.bytes.View()));
        return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
    }

    Result<NodeNameCheck> BuildNodeRename(const GraphReadView& view, const Graph& graph,
                                          const GraphNode& node, StringView name,
                                          Allocator& allocator,
                                          GraphCommandList& out) const noexcept override {
        static_cast<void>(view);
        using Checked = Result<NodeNameCheck>;
        ++renameBuilds;
        if (name.ByteCount() > MaxTestNameBytes) {
            return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::TooLong});
        }

        if (CompareNameText(name, ReservedTestName) == 0) {
            return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::Reserved});
        }

        for (const char letter : name) {
            if (letter == InvalidTestNameLetter.Data()[0]) {
                return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::InvalidCharacter,
                                                      .invalidCharacter = InvalidTestNameLetter});
            }
        }

        const StringView old = ReadNameRecord(allocator, node.properties.bytes.View());
        for (const GraphNode& other : graph.nodes) {
            if (other.type == named && !(other.id == node.id) &&
                CompareNameText(ReadNameRecord(allocator, other.properties.bytes.View()), name) ==
                    0) {
                return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::Taken});
            }
        }

        Array<uint8> bytes(allocator);
        auto written = WriteNameRecord(name, bytes);
        for (const GraphNode& other : graph.nodes) {
            const bool uses =
                other.type == user &&
                CompareNameText(ReadNameRecord(allocator, other.properties.bytes.View()), old) == 0;
            if (written && (uses || other.id == node.id)) {
                written = out.SetNodeProperties(graph.id, other.id, bytes.View());
            }
        }

        return written ? Checked::Success(NodeNameCheck{}) : Checked::Failure(written.Error());
    }

    Name named;
    Name user;
    // BuildNodeRename이 불린 횟수다.
    mutable uint32 renameBuilds = 0;

private:
    TestEnv& env_;
};

// 이름이 있는 종류를 등록한다. env보다 뒤에 만들고, 문서보다 앞에 만든다.
struct NameEnv {
    explicit NameEnv(TestEnv& testEnv) noexcept : env(testEnv), schema(testEnv) {
        schema.named = env.Intern("Test.Named");
        schema.user = env.Intern("Test.NameUser");
        env.schema.extension = &schema;
        const PinDescriptor pins[] = {OutputPin(env.pinResult, TestFloatType, "Result")};
        NodeTypeDescriptor named;
        named.type = schema.named;
        named.propertiesStruct = TestNameStruct;
        named.staticPins = pins;
        named.ownedGraphs = NamedOwnedGraphs;
        named.menu.displayName = "Named";

        NodeTypeDescriptor user;
        user.type = schema.user;
        user.propertiesStruct = TestNameStruct;
        user.staticPins = pins;
        user.menu.displayName = "Name User";
        ready = env.ready && env.Register(named) && env.Register(user);
    }

    ~NameEnv() {
        env.schema.extension = nullptr;
    }

    NameEnv(const NameEnv&) = delete;
    NameEnv& operator=(const NameEnv&) = delete;

    TestEnv& env;
    NameSchema schema;
    bool ready = false;
};

// 표본의 주 그래프에 Alpha와 Beta, Alpha를 적은 노드를 더한다(MutatorEnv의 prepare).
inline bool AddNamedNodes(TestEnv& env, Sample& sample) noexcept {
    bool ok = true;
    const auto place = [&](Guid id, StringView type, StringView name, float x) noexcept {
        GraphNode node = MakeNode(env, id, env.Intern(type));
        ok = ok && WriteNameRecord(name, node.properties.bytes).IsOk() &&
             sample.Main().nodes.TryPushBack(Move(node)).IsOk() &&
             sample.layout.graphs[0].nodes.TryPushBack(MakeLayout(env, id, x, 420.0f)).IsOk();
    };
    place(NamedAlpha, "Test.Named", "Alpha", 40.0f);
    place(NamedBeta, "Test.Named", "Beta", 280.0f);
    place(NameUserOfAlpha, "Test.NameUser", "alpha", 520.0f);

    const auto own = [&](Guid id, Guid owner) noexcept {
        auto graph = sample.document.graphs.TryEmplaceBack(env.allocator);
        auto layout = sample.layout.graphs.TryEmplaceBack(env.allocator);
        ok = ok && graph && layout && layout.Value()->title.TryAssign("Body");
        if (!ok) {
            return;
        }

        graph.Value()->id = id;
        graph.Value()->role = GraphRole::DomainDefined;
        graph.Value()->domainRole = NamedRole;
        graph.Value()->ownerNode = owner;
        layout.Value()->graph = id;
    };
    own(NamedAlphaGraph, NamedAlpha);
    own(NamedBetaGraph, NamedBeta);
    return ok && env.ready;
}

} // namespace rocks::nodegraph_test
