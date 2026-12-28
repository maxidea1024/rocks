#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>

// PU8f3 렌더러 정보 포트 판 올림 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.5·9.14.12절): Mesh 판 0 호출 셋이 판 1로 오르고
// GetMeshLocalBounds에 OutSize 출력 핀이 생기며 간선이 남는다. 다시 부르면 AlreadyCurrent, 모르는
// 이름은 건너뛰고, Sprite 판 0은 이미 판 0이 최신이다.
namespace plume_renderer_info_port_upgrade_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

constexpr StringView MeshType = "MeshRendererInfoPort";
constexpr StringView SpriteType = "SpriteRendererInfoPort";
constexpr StringView MeshMemberPin = "MeshRendererInfo";
constexpr StringView SpriteMemberPin = "SpriteRendererInfo";
constexpr uint32 OldVersion = 0;
constexpr uint32 MeshFunctionVersion = 1;
constexpr usize MeshBoundsOutputs = 3;

Guid AddInput(PlumeSchemaDocument& doc, StringView name, StringView type) noexcept {
    PlumeInputNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    return doc.Add(PlumeNodeKind::Input, properties);
}

Guid AddSink(PlumeSchemaDocument& doc, StringView type) noexcept {
    PlumeCustomCodeNodeProperties properties(doc.env.objects.ObjectAllocator());
    if (!properties.inputs.TryPushBack(doc.env.Pin("In", type))) {
        platform::Fatal("Plume renderer info upgrade test pin was not added");
    }

    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

// 포트 함수 호출 노드다(이름·판·핀은 저장된 그대로 — 옛 문서를 흉내 낸다).
Guid AddPortCall(PlumeSchemaDocument& doc, StringView portType, StringView function, uint32 version,
                 std::initializer_list<PlumeGraphPin> inputs,
                 std::initializer_list<PlumeGraphPin> outputs) noexcept {
    PlumeCallNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(function);
    properties.portType = doc.env.Intern(portType);
    properties.function = doc.env.Intern(function);
    properties.functionVersion = version;
    for (const PlumeGraphPin& pin : inputs) {
        if (!properties.inputs.TryPushBack(pin)) {
            platform::Fatal("Plume renderer info upgrade test input was not added");
        }
    }

    for (const PlumeGraphPin& pin : outputs) {
        if (!properties.outputs.TryPushBack(pin)) {
            platform::Fatal("Plume renderer info upgrade test output was not added");
        }
    }

    return doc.Add(PlumeNodeKind::Call, properties);
}

const PlumePortUpgradeEntry* FindEntry(const Array<PlumePortUpgradeEntry>& entries,
                                       Guid node) noexcept {
    for (const PlumePortUpgradeEntry& entry : entries) {
        if (entry.node == node) {
            return &entry;
        }
    }

    return nullptr;
}

bool HasEdge(PlumeSchemaDocument& doc, Guid from, StringView fromPin, Guid to,
             StringView toPin) noexcept {
    for (const nodegraph::GraphEdge& edge : doc.Main().edges) {
        if (edge.fromNode == from && edge.fromPin == doc.env.Intern(fromPin) && edge.toNode == to &&
            edge.toPin == doc.env.Intern(toPin)) {
            return true;
        }
    }

    return false;
}

void LoadCall(PlumeSchemaEnv& env, const nodegraph::GraphNode& node,
              PlumeCallNodeProperties& out) noexcept {
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(), TypeKind::Struct);
    if (!lease || !LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                    node.properties.bytes.View(), lease.Value(), &out)) {
        platform::Fatal("Plume renderer info upgrade test call properties were not loaded");
    }
}

// 노드가 판 1로 올랐는지 본다(entry 0 → 1, 속성 이름 그대로·functionVersion 1).
bool UpgradedToCurrent(PlumeSchemaEnv& env, PlumeSchemaDocument& doc,
                       const Array<PlumePortUpgradeEntry>& results, Guid node,
                       StringView function) noexcept {
    const PlumePortUpgradeEntry* entry = FindEntry(results, node);
    if (entry == nullptr || entry->result != PlumePortUpgradeResult::Upgraded ||
        entry->fromVersion != OldVersion || entry->toVersion != MeshFunctionVersion) {
        return false;
    }

    PlumeCallNodeProperties properties(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(node), properties);
    return properties.function == env.Intern(function) &&
           properties.functionVersion == MeshFunctionVersion;
}

} // namespace

TEST(PlumeRendererInfoPort_Upgrade) {
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const PlumeGraphPin mesh = env.Pin(MeshMemberPin, MeshType);
    const PlumeGraphPin sprite = env.Pin(SpriteMemberPin, SpriteType);

    // Mesh 판 0 호출 셋. GetMeshLocalBounds는 UE 판 0 출력(OutSize 없음)과 간선을 둔다.
    const Guid port = AddInput(doc, "Renderer", MeshType);
    const Guid index = AddInput(doc, "Index", "int");
    const Guid count = AddPortCall(doc, MeshType, "GetNumMeshes", OldVersion, {mesh},
                                   {env.Pin("OutNumMeshes", "int")});
    const Guid bounds = AddPortCall(
        doc, MeshType, "GetMeshLocalBounds", OldVersion, {mesh, env.Pin("MeshIndex", "int")},
        {env.Pin("OutMinBounds", "vec3"), env.Pin("OutMaxBounds", "vec3")});
    const Guid subUv =
        AddPortCall(doc, MeshType, "GetSubUVDetails", OldVersion, {mesh},
                    {env.Pin("BlendEnabled", "bool"), env.Pin("SubImageSize", "vec2")});
    const Guid unknown = AddPortCall(doc, MeshType, "Frobnicate", OldVersion, {mesh}, {});
    const Guid spriteCall =
        AddPortCall(doc, SpriteType, "GetSubUVDetails", OldVersion, {sprite},
                    {env.Pin("BlendEnabled", "bool"), env.Pin("SubImageSize", "vec2")});
    const Guid minSink = AddSink(doc, "vec3");
    const Guid maxSink = AddSink(doc, "vec3");
    doc.Connect(port, "Output", bounds, MeshMemberPin);
    doc.Connect(index, "Output", bounds, "MeshIndex");
    doc.Connect(bounds, "OutMinBounds", minSink, "In");
    doc.Connect(bounds, "OutMaxBounds", maxSink, "In");
    REQUIRE(doc.ready);

    Array<PlumePortUpgradeEntry> results(env.allocator);
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    CHECK(UpgradedToCurrent(env, doc, results, count, "GetNumMeshes"));
    CHECK(UpgradedToCurrent(env, doc, results, bounds, "GetMeshLocalBounds"));
    CHECK(UpgradedToCurrent(env, doc, results, subUv, "GetSubUVDetails"));
    // 모르는 이름은 건너뛴다(컴파일 오류 — PU8b). Sprite 판 0은 최신이다.
    CHECK(FindEntry(results, unknown) == nullptr);
    REQUIRE(FindEntry(results, spriteCall) != nullptr);
    CHECK(FindEntry(results, spriteCall)->result == PlumePortUpgradeResult::AlreadyCurrent);

    // GetMeshLocalBounds: 서술 출력 핀 셋(OutSize 생김), 입력·출력 간선은 남는다.
    PlumeCallNodeProperties properties(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(bounds), properties);
    REQUIRE(properties.outputs.Size() == MeshBoundsOutputs);
    CHECK(properties.outputs[0].name == env.Intern("OutMinBounds"));
    CHECK(properties.outputs[1].name == env.Intern("OutMaxBounds"));
    CHECK(properties.outputs[2].name == env.Intern("OutSize"));
    CHECK(properties.outputs[2].type == env.Intern("vec3"));
    CHECK(HasEdge(doc, port, "Output", bounds, MeshMemberPin));
    CHECK(HasEdge(doc, index, "Output", bounds, "MeshIndex"));
    CHECK(HasEdge(doc, bounds, "OutMinBounds", minSink, "In"));
    CHECK(HasEdge(doc, bounds, "OutMaxBounds", maxSink, "In"));
    CHECK(doc.Find(bounds)->retainedPins.IsEmpty());

    // 다시 부르면 올린 노드는 AlreadyCurrent다.
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    for (const Guid node : {count, bounds, subUv}) {
        REQUIRE(FindEntry(results, node) != nullptr);
        CHECK(FindEntry(results, node)->result == PlumePortUpgradeResult::AlreadyCurrent);
    }
}

} // namespace plume_renderer_info_port_upgrade_tests_file
