#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/DebugDrawPort.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <EnginePlume/StaticMeshPortIssues.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "EnginePlumeEffectFixture.h"

// PU8g3d StaticMesh 포트 문제 판정 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.10절·9.20.13절 "쿠킹·끝에서 끝"): NoMesh·
// DefaultMeshUnused의 조건, out 끝에 더함, Default가 아닌 모드 넷, 미리보기 메시·원천 Actor만 있을
// 때, 오류(null·다른 class·할당 실패).
namespace engine_plume_static_mesh_issue_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

Allocator& IssueTestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 판정할 칸 셋과 모드다. 참조는 비었는지만 본다(PUD361).
struct IssueCase {
    PlumeStaticMeshSourceMode mode = PlumeStaticMeshSourceMode::Default;
    bool defaultMesh = false;
    bool previewMesh = false;
    bool sourceActor = false;
};

// 한 포트 객체를 만들고 칸을 채운 뒤 판정한 결과다. 만들기·판정이 실패하면 ok가 거짓이다.
struct IssueResult {
    bool ok = false;
    usize count = 0;
    StaticMeshPortIssueKind kinds[2] = {};
};

IssueResult Judge(EffectFixture& fixture, const IssueCase& input) noexcept {
    IssueResult result;
    ObjectRegistry& registry = fixture.world->Objects();
    auto created =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    if (!created) {
        return result;
    }

    RootRef<StaticMeshPort> root = Move(created.Value());
    {
        auto writable =
            registry.ResolveForWrite<StaticMeshPort>(fixture.world->Access(), root.Handle());
        if (!writable) {
            return result;
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return result;
        }

        StaticMeshPort& port = *pointer.Value();
        const AssetId mesh{Guid{0x4953535545ull, 3}};
        port.sourceMode = input.mode;
        if (input.defaultMesh && !port.defaultMesh.TryAssign(mesh, StringView())) {
            return result;
        }

        if (input.previewMesh && !port.previewMesh.TryAssign(mesh, StringView())) {
            return result;
        }

        if (input.sourceActor) {
            port.sourceActor.entity = Guid{0x4143544f52ull, 5};
        }
    }

    Array<StaticMeshPortIssue> issues(IssueTestAllocator());
    if (!StaticMeshPortIssues(registry, fixture.world->Access(), root.Handle(), issues) ||
        issues.Size() > 2) {
        return result;
    }

    // 포트 문제 모으기(PU8h — 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절)도 같은 kind를 같은
    // 차례로 낸다.
    if (!RegisterEnginePlumePorts()) {
        return result;
    }

    Array<PlumePortIssue> collected(IssueTestAllocator());
    const PlumePortIssueContext context{.registry = registry,
                                        .access = fixture.world->Access(),
                                        .port = root.Handle(),
                                        .system = ObjectHandle(),
                                        .compiled = nullptr,
                                        .source = PlumePortIssueNoSource};
    if (!PlumeCollectPortIssues(context, collected) || collected.Size() != issues.Size()) {
        return result;
    }

    result.ok = true;
    result.count = issues.Size();
    for (usize index = 0; index < issues.Size(); ++index) {
        result.kinds[index] = issues[index].kind;
        result.ok = result.ok && collected[index].kind == static_cast<uint32>(issues[index].kind);
    }

    return result;
}

// 둘의 조건: 모두 비면 NoMesh 하나, Default 모드 기본 메시면 DefaultMeshUnused 하나. 둘은 함께 날
// 수 없다(DefaultMeshUnused는 기본 메시가 있어야 하고 NoMesh는 없어야 한다). 판정은 UE 차례대로
// 둘을 모두 본다(else if가 아님 — 9.20.10절).
TEST(EnginePlumeStaticMeshIssue_Conditions) {
    EffectFixture fixture;
    REQUIRE(fixture.started);

    const IssueResult empty = Judge(fixture, IssueCase{});
    REQUIRE(empty.ok);
    CHECK(empty.count == 1);
    CHECK(empty.kinds[0] == StaticMeshPortIssueKind::NoMesh);

    const IssueResult unused = Judge(fixture, IssueCase{.defaultMesh = true});
    REQUIRE(unused.ok);
    CHECK(unused.count == 1);
    CHECK(unused.kinds[0] == StaticMeshPortIssueKind::DefaultMeshUnused);

    // 원천 Actor·미리보기 메시가 함께 있어도 Default 모드 기본 메시 경고는 남는다(UE 조건이 모드와
    // 기본 메시만 본다).
    const IssueResult all =
        Judge(fixture, IssueCase{.defaultMesh = true, .previewMesh = true, .sourceActor = true});
    REQUIRE(all.ok);
    CHECK(all.count == 1);
    CHECK(all.kinds[0] == StaticMeshPortIssueKind::DefaultMeshUnused);
}

// Default가 아닌 모드 넷: 기본 메시가 있어도 DefaultMeshUnused가 없고, 아무것도 없으면 NoMesh다(UE
// NoMesh 조건은 모드를 보지 않는다).
TEST(EnginePlumeStaticMeshIssue_OtherModes) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const PlumeStaticMeshSourceMode modes[] = {PlumeStaticMeshSourceMode::Source,
                                               PlumeStaticMeshSourceMode::AttachParent,
                                               PlumeStaticMeshSourceMode::DefaultMeshOnly,
                                               PlumeStaticMeshSourceMode::MeshParameterBinding};
    for (const PlumeStaticMeshSourceMode mode : modes) {
        const IssueResult withMesh = Judge(fixture, IssueCase{.mode = mode, .defaultMesh = true});
        REQUIRE(withMesh.ok);
        CHECK(withMesh.count == 0);

        const IssueResult nothing = Judge(fixture, IssueCase{.mode = mode});
        REQUIRE(nothing.ok);
        CHECK(nothing.count == 1);
        CHECK(nothing.kinds[0] == StaticMeshPortIssueKind::NoMesh);
    }
}

// 미리보기 메시만, 원천 Actor만 있으면 NoMesh가 없다(셋 가운데 하나라도 있으면 메시가 있다).
TEST(EnginePlumeStaticMeshIssue_PreviewOrActorOnly) {
    EffectFixture fixture;
    REQUIRE(fixture.started);

    const IssueResult preview = Judge(fixture, IssueCase{.previewMesh = true});
    REQUIRE(preview.ok);
    CHECK(preview.count == 0);

    const IssueResult actor = Judge(fixture, IssueCase{.sourceActor = true});
    REQUIRE(actor.ok);
    CHECK(actor.count == 0);
}

// 판정은 문제를 out 끝에 더한다(앞 항목을 지우지 않는다 — 여러 포트를 한 목록에 모은다).
TEST(EnginePlumeStaticMeshIssue_Appends) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectRegistry& registry = fixture.world->Objects();
    auto created =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    REQUIRE(created);
    RootRef<StaticMeshPort> root = Move(created.Value());

    Array<StaticMeshPortIssue> issues(IssueTestAllocator());
    REQUIRE(issues.TryPushBack(StaticMeshPortIssue{StaticMeshPortIssueKind::DefaultMeshUnused}));
    REQUIRE(StaticMeshPortIssues(registry, fixture.world->Access(), root.Handle(), issues));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[0].kind == StaticMeshPortIssueKind::DefaultMeshUnused);
    CHECK(issues[1].kind == StaticMeshPortIssueKind::NoMesh);
}

// 오류: null port InvalidArgument, 다른 포트 class TypeMismatch(out은 그대로), 문제 목록 할당 실패
// OutOfMemory.
// 모으기와 고침(PU8h): DefaultMeshUnused 고침이 defaultMesh를 비우면 NoMesh가 남는다. NoMesh는
// 고침이 없다. 이미 빈 defaultMesh의 고침은 NotFound다.
TEST(EnginePlumeStaticMeshIssue_CollectAndFix) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    REQUIRE(RegisterEnginePlumePorts().IsOk());
    ObjectRegistry& registry = fixture.world->Objects();
    auto created =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    REQUIRE(created);
    RootRef<StaticMeshPort> root = Move(created.Value());
    {
        auto writable =
            registry.ResolveForWrite<StaticMeshPort>(fixture.world->Access(), root.Handle());
        REQUIRE(writable);
        REQUIRE(writable.Value().Get().Value()->defaultMesh.TryAssign(
            AssetId{Guid{0x4953535545ull, 3}}, StringView()));
    }

    const PlumePortIssueContext context{.registry = registry,
                                        .access = fixture.world->Access(),
                                        .port = root.Handle(),
                                        .system = ObjectHandle(),
                                        .compiled = nullptr,
                                        .source = PlumePortIssueNoSource};
    Array<PlumePortIssue> issues(IssueTestAllocator());
    REQUIRE(PlumeCollectPortIssues(context, issues));
    REQUIRE(issues.Size() == 1);
    const uint32 unused = static_cast<uint32>(StaticMeshPortIssueKind::DefaultMeshUnused);
    CHECK(issues[0].kind == unused);
    const PlumePortIssueKindDesc* kind =
        PlumePortRegistry::FindIssueKind(issues[0].portType, unused);
    REQUIRE((kind != nullptr && kind->fix != nullptr));
    CHECK(kind->severity == PlumePortIssueSeverity::Warning);
    REQUIRE(kind->fix(context, issues[0]));
    CHECK(fixture.world->Objects()
              .Resolve<StaticMeshPort>(fixture.world->Access(), root.Handle())
              .Value()
              .Get()
              .Value()
              ->defaultMesh.IsNull());
    CHECK(kind->fix(context, issues[0]).Error() == ErrorCode::NotFound);
    issues.Clear();
    REQUIRE(PlumeCollectPortIssues(context, issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == static_cast<uint32>(StaticMeshPortIssueKind::NoMesh));
    const PlumePortIssueKindDesc* noMesh =
        PlumePortRegistry::FindIssueKind(issues[0].portType, issues[0].kind);
    REQUIRE(noMesh != nullptr);
    CHECK(noMesh->fix == nullptr);

    // 종류 글: 키·원문이 비지 않고 키가 겹치지 않는다(9.23.7절 KindText — 이 모듈 포트 몫).
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(issues[0].portType);
    REQUIRE(desc != nullptr);
    CHECK(desc->issueKinds.Size() == 2);
    for (usize index = 0; index < desc->issueKinds.Size(); ++index) {
        const PlumePortIssueKindDesc& entry = desc->issueKinds[index];
        CHECK((!entry.summary.key.IsEmpty() && !entry.message.key.IsEmpty() &&
               !entry.summary.source.IsEmpty() && !entry.message.source.IsEmpty()));
        CHECK(entry.summary.key != entry.message.key);
        for (usize other = 0; other < index; ++other) {
            CHECK(desc->issueKinds[other].summary.key != entry.summary.key);
            CHECK(desc->issueKinds[other].message.key != entry.message.key);
        }
    }
}

TEST(EnginePlumeStaticMeshIssue_Errors) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectRegistry& registry = fixture.world->Objects();
    Array<StaticMeshPortIssue> issues(IssueTestAllocator());

    auto nullPort = StaticMeshPortIssues(registry, fixture.world->Access(), ObjectHandle{}, issues);
    CHECK((!nullPort && nullPort.Error() == ErrorCode::InvalidArgument));

    auto other =
        registry.NewObject<DebugDrawPort>(fixture.world->Access(), TypeIdOf<DebugDrawPort>());
    REQUIRE(other);
    RootRef<DebugDrawPort> otherRoot = Move(other.Value());
    auto mismatch =
        StaticMeshPortIssues(registry, fixture.world->Access(), otherRoot.Handle(), issues);
    CHECK((!mismatch && mismatch.Error() == ErrorCode::TypeMismatch));
    CHECK(issues.IsEmpty());

    auto created =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    REQUIRE(created);
    RootRef<StaticMeshPort> root = Move(created.Value());
    test::NFailAllocator failingAllocator(IssueTestAllocator());
    Array<StaticMeshPortIssue> failing(failingAllocator);
    failingAllocator.FailFromAttempt(1);
    auto outOfMemory =
        StaticMeshPortIssues(registry, fixture.world->Access(), root.Handle(), failing);
    CHECK((!outOfMemory && outOfMemory.Error() == ErrorCode::OutOfMemory));
    CHECK(failing.IsEmpty());
}

} // namespace engine_plume_static_mesh_issue_tests_file

#endif
