#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumePortCalls.h>

// PU8f5 ParticleRead 포트 판 올림 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.2·9.16.11절): 판 0의 "Get Spawned ID At Index"는 renamedTo로
// "Get ID At Spawn Index" 판 1에 오르고(간선 유지), 다른 함수는 이름·specifier 그대로 판만 오른다.
namespace plume_particle_read_port_upgrade_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

constexpr StringView ReadType = "ParticleReadPort";
constexpr StringView ReadMemberPin = "Particle Reader";
constexpr StringView LegacySpawnedId = "Get Spawned ID At Index";
constexpr StringView SpawnedId = "Get ID At Spawn Index";
constexpr StringView ColorById = "Get Color By ID";
constexpr StringView AttributeKey = "Attribute";
constexpr StringView AttributeValue = "Color";
constexpr uint32 OldVersion = 0;
constexpr uint32 ReadFunctionVersion = 1;

Guid AddInput(PlumeSchemaDocument& doc, StringView name, StringView type) noexcept {
    PlumeInputNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    return doc.Add(PlumeNodeKind::Input, properties);
}

// 판 0 포트 함수 호출 노드다(이름·판·specifier는 저장된 그대로 — 옛 문서를 흉내 낸다).
Guid AddReadCall(PlumeSchemaDocument& doc, StringView function, bool attribute,
                 std::initializer_list<PlumeGraphPin> inputs) noexcept {
    PlumeCallNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(function);
    properties.portType = doc.env.Intern(ReadType);
    properties.function = doc.env.Intern(function);
    properties.functionVersion = OldVersion;
    for (const PlumeGraphPin& pin : inputs) {
        if (!properties.inputs.TryPushBack(pin)) {
            platform::Fatal("Plume particle read upgrade test pin was not added");
        }
    }

    if (attribute) {
        PlumePortSpecifierValue specifier;
        specifier.key = doc.env.Intern(AttributeKey);
        specifier.value = doc.env.Intern(AttributeValue);
        if (!properties.specifiers.TryPushBack(specifier)) {
            platform::Fatal("Plume particle read upgrade test specifier was not added");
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

void LoadCall(PlumeSchemaEnv& env, const nodegraph::GraphNode& node,
              PlumeCallNodeProperties& out) noexcept {
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(), TypeKind::Struct);
    if (!lease || !LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                    node.properties.bytes.View(), lease.Value(), &out)) {
        platform::Fatal("Plume particle read upgrade test call properties were not loaded");
    }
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

} // namespace

TEST(PlumeParticleRead_Upgrade) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const PlumeGraphPin member = env.Pin(ReadMemberPin, ReadType);
    const Guid legacy =
        AddReadCall(doc, LegacySpawnedId, false, {member, env.Pin("Spawn Index", "int")});
    const Guid color = AddReadCall(doc, ColorById, true, {member, env.Pin("Particle ID", "id")});
    const Guid port = AddInput(doc, "Reader", ReadType);
    const Guid slot = AddInput(doc, "Slot", "int");
    doc.Connect(port, "Output", legacy, ReadMemberPin);
    doc.Connect(slot, "Output", legacy, "Spawn Index");
    REQUIRE(doc.ready);

    Array<PlumePortUpgradeEntry> results(env.allocator);
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    for (const Guid node : {legacy, color}) {
        const PlumePortUpgradeEntry* entry = FindEntry(results, node);
        REQUIRE(entry != nullptr);
        CHECK(entry->result == PlumePortUpgradeResult::Upgraded);
        CHECK(entry->fromVersion == OldVersion);
        CHECK(entry->toVersion == ReadFunctionVersion);
    }

    // 옛 이름은 새 이름 판 1로 오르고 간선·핀은 그대로다.
    PlumeCallNodeProperties renamed(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(legacy), renamed);
    CHECK(renamed.function == env.Intern(SpawnedId));
    CHECK(renamed.functionVersion == ReadFunctionVersion);
    REQUIRE(renamed.inputs.Size() == 2);
    CHECK(renamed.inputs[0].name == env.Intern(ReadMemberPin));
    CHECK(renamed.inputs[1].name == env.Intern("Spawn Index"));
    CHECK(renamed.specifiers.IsEmpty());
    CHECK(HasEdge(doc, port, "Output", legacy, ReadMemberPin));
    CHECK(HasEdge(doc, slot, "Output", legacy, "Spawn Index"));

    // 다른 함수는 이름·specifier 그대로 판만 오른다.
    PlumeCallNodeProperties kept(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(color), kept);
    CHECK(kept.function == env.Intern(ColorById));
    CHECK(kept.functionVersion == ReadFunctionVersion);
    REQUIRE(kept.specifiers.Size() == 1);
    CHECK(kept.specifiers[0].key == env.Intern(AttributeKey));
    CHECK(kept.specifiers[0].value == env.Intern(AttributeValue));

    // 다시 부르면 AlreadyCurrent다.
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    for (const Guid node : {legacy, color}) {
        const PlumePortUpgradeEntry* entry = FindEntry(results, node);
        REQUIRE(entry != nullptr);
        CHECK(entry->result == PlumePortUpgradeResult::AlreadyCurrent);
    }
}

} // namespace plume_particle_read_port_upgrade_tests_file
