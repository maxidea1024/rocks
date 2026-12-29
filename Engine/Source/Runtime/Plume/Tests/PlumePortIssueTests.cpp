#include "../Private/PlumeParticleReadPortNames.h"

#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterPropertiesIssueKind.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeParticleReadIssueKind.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixtureIssuePort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

#if ROCKS_WITH_EDITOR_DATA

// PU8h1 포트 문제 수집 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2·9.23.3·9.23.7절): 등록 검사·같은 서술 비교, 모으기
// 틀(근원 검사·모르는 kind·실패 때 out), 고침, EmitterProperties·ParticleRead 판정, 모든 등록
// 포트의 종류 테이블.
namespace plume_port_issue_tests_file {

using namespace rocks;
using namespace rocks::plume_hand_test;
using plume_compiler_test::PlumeCompilerTestLogs;

namespace {

namespace read_names = plume_particle_read_port;

constexpr uint64 SystemPackageId = 0x50553848'00000001ull;
constexpr uint64 EmitterPackageId = 0x50553848'00000002ull;
constexpr StringView RejectTemplate =
    "Plume port {Port} function {Function} argument {Argument}: {Problem}";
constexpr StringView UnknownKindTemplate =
    "Plume port {Class} reported issue kind {Kind} that its descriptor does not list";

// Plume·fixture 타입을 등록한 객체 Registry다.
struct IssueScene {
    static constexpr usize MaxPackages = 4;

    IssueScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() &&
                RegisterPlumeEngineTypes().IsOk();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    ObjectAccessContext Access() noexcept {
        return Registry().OwnerAccess();
    }

    ObjectHandle NewAsset(uint64 id, TypeId type) noexcept {
        if (packageCount == MaxPackages) {
            return ObjectHandle{};
        }

        auto made = NewPackage(Registry(), Access(), asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle package = made.Value().Handle();
        packages[packageCount++] = Move(made.Value());
        return asset_test::Make<Asset>(Registry(), type, package, "");
    }

    template <class T>
    ObjectHandle New(ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Registry(), TypeIdOf<T>(), outer, name);
    }

    template <class T, class Fn>
    bool With(ObjectHandle owner, Fn&& fn) noexcept {
        return asset_test::WithBorrow<T>(Registry(), owner, fn);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Registry(), handle);
    }

    // emitter 아래 판(id)을 만들고 versions에 더한다.
    ObjectHandle NewVersion(ObjectHandle emitter, StringView name, Guid id) noexcept {
        const ObjectHandle version = New<PlumeEmitterVersion>(emitter, name);
        if (version.IsNull() ||
            !With<PlumeEmitterVersion>(version,
                                       [&](PlumeEmitterVersion& value) noexcept {
                                           value.version.id = id;
                                           return true;
                                       }) ||
            !With<PlumeEmitter>(emitter, [&](PlumeEmitter& value) noexcept {
                return Registry().AddReference(Access(), emitter, value.versions, version).IsOk();
            })) {
            return ObjectHandle{};
        }

        return version;
    }

    // system에 이름 name·판 version의 slot을 더한다.
    bool AddSlot(ObjectHandle system, ObjectHandle emitter, StringView name,
                 Guid version) noexcept {
        auto interned = env.names.TryIntern(name);
        if (!interned) {
            return false;
        }

        return With<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = Registry().AddElement(Access(), system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.name = interned.Value();
            slot.emitterVersion = version;
            return Registry()
                .SetElementReference(Access(), system, value.emitters, added.Value(), slot.emitter,
                                     emitter)
                .IsOk();
        });
    }

    PlumePortIssueContext Context(ObjectHandle port, ObjectHandle system,
                                  const PlumeCompiledSystemData* compiled,
                                  uint32 source = PlumePortIssueNoSource) noexcept {
        access = Access();
        return PlumePortIssueContext{.registry = Registry(),
                                     .access = access,
                                     .port = port,
                                     .system = system,
                                     .compiled = compiled,
                                     .source = source};
    }

    asset_test::AssetEnv env;
    RootRef<Package> packages[MaxPackages];
    usize packageCount = 0;
    ObjectAccessContext access;
    bool ready = false;
};

// 시험 포트를 등록한다(프로세스에 한 번 — 다시 불러도 같은 타입).
PlumeTypeId IssuePortType(IssueScene& scene) noexcept {
    auto type = PlumePortRegistry::Register(scene.env.types, PlumeFixtureIssuePortDesc());
    return type ? type.Value() : PlumeTypeId{};
}

PlumeTypeId PortTypeOf(TypeId objectType) noexcept {
    auto type = PlumePortRegistry::FindByObjectType(objectType);
    return type ? type.Value() : PlumeTypeId{};
}

// 근원 하나를 더하고 번호를 돌려준다(script·element는 origin 원소).
uint32 AddSource(PlumeCompiledSystemData& data, PlumeTypeId type, StringView name,
                 int32 script = -1, int32 element = -1) noexcept {
    PlumeCompiledPortSourceData source(TestAllocator());
    source.kind = PlumePortSourceKind::Object;
    source.type = type;
    Need(static_cast<bool>(source.name.TryAssign(name)), "source name failed");
    source.script = script;
    source.element = element;
    Need(static_cast<bool>(data.portSources.TryPushBack(Move(source))), "source failed");
    return static_cast<uint32>(data.portSources.Size() - 1);
}

// script에 근원 source 원소 하나를 둔다(sourceEmitter는 Self 풀이의 origin 이름).
uint16 AddElement(PlumeCompiledScriptData& script, uint32 source,
                  StringView sourceEmitter = StringView()) noexcept {
    PlumeCompiledPortData port(TestAllocator());
    Need(static_cast<bool>(port.name.TryAssign("Read")) &&
             static_cast<bool>(port.sourceEmitter.TryAssign(sourceEmitter)),
         "port element failed");
    port.source = source;
    Need(static_cast<bool>(script.ports.TryPushBack(Move(port))), "port failed");
    return static_cast<uint16>(script.ports.Size() - 1);
}

// 원소 port에 function 선언을 더한다(attribute가 있으면 specifier Attribute).
void AddRead(PlumeCompiledScriptData& script, uint16 port, StringView function,
             StringView attribute = StringView(), bool attributed = false) noexcept {
    PlumeCompiledExternalData external(TestAllocator());
    external.port = port;
    external.functionVersion = read_names::FunctionVersion;
    Need(static_cast<bool>(external.function.TryAssign(function)), "function name failed");
    if (attributed || !attribute.IsEmpty()) {
        PlumeCompiledSpecifierData specifier(TestAllocator());
        Need(static_cast<bool>(specifier.key.TryAssign(read_names::AttributeSpecifier)) &&
                 static_cast<bool>(specifier.value.TryAssign(attribute)),
             "specifier failed");
        Need(static_cast<bool>(external.specifiers.TryPushBack(Move(specifier))),
             "specifier push failed");
    }

    Need(static_cast<bool>(script.externals.TryPushBack(Move(external))), "external failed");
}

// 문제 목록이 (kind, detail) 차례와 같은가.
struct Expected {
    uint32 kind;
    StringView detail;
};

template <usize Count>
bool Same(const Array<PlumePortIssue>& issues, PlumeTypeId type,
          const Expected (&expected)[Count]) noexcept {
    if (issues.Size() != Count) {
        return false;
    }

    usize index = 0;
    for (const Expected& wanted : expected) {
        const PlumePortIssue& issue = issues[index++];
        if (issue.portType != type || issue.kind != wanted.kind ||
            issue.detail.View() != wanted.detail) {
            return false;
        }
    }

    return true;
}

// 글의 자리 표시가 모두 {0}인가(detail 하나만 넣는다 — 9.23.2절).
bool OnlyDetailPlaceholder(StringView text) noexcept {
    const char* data = text.Data();
    const usize size = text.ByteCount();
    for (usize index = 0; index < size; ++index) {
        if (data[index] != '{') {
            continue;
        }

        if (index + 2 >= size || data[index + 1] != '0' || data[index + 2] != '}') {
            return false;
        }
    }

    return true;
}

// 시스템 둘(이미터 A·B·C slot)과 그 판이다. A 판은 persistentIds가 거짓이다.
struct BindingRig {
    explicit BindingRig(IssueScene& scene) noexcept : scene(scene) {
        system = scene.NewAsset(SystemPackageId, TypeIdOf<PlumeSystem>());
        emitter = scene.NewAsset(EmitterPackageId, TypeIdOf<PlumeEmitter>());
        versionA = scene.NewVersion(emitter, "VA", VersionA);
        versionB = scene.NewVersion(emitter, "VB", VersionB);
        made = !system.IsNull() && !emitter.IsNull() && !versionA.IsNull() && !versionB.IsNull() &&
               scene.AddSlot(system, emitter, "A", VersionA) &&
               scene.AddSlot(system, emitter, "B", VersionB) &&
               scene.AddSlot(system, emitter, "C", VersionB);
        // 컴파일 결과: A 켜짐(입자 Particles.Age float·Particles.Tag int), B 꺼짐, C 켜짐.
        const HandOptions options;
        AddEmitter(compiled, "A", true, options.emitterStateColumn, options);
        AddEmitter(compiled, "B", false, PlumeNoControlColumn, options);
        AddEmitter(compiled, "C", true, PlumeNoControlColumn, options);
    }

    static constexpr Guid VersionA = Guid{0x50553848u, 0x11u};
    static constexpr Guid VersionB = Guid{0x50553848u, 0x12u};

    IssueScene& scene;
    ObjectHandle system;
    ObjectHandle emitter;
    ObjectHandle versionA;
    ObjectHandle versionB;
    PlumeCompiledSystemData compiled;
    bool made = false;
};

// 결합 binding의 T 포트를 만든다(실패면 null).
template <class Port>
ObjectHandle BindingPort(IssueScene& scene, ObjectHandle outer, StringView name,
                         PlumeEmitterBindingMode mode, StringView emitter) noexcept {
    const ObjectHandle port = scene.New<Port>(outer, name);
    if (port.IsNull() || !scene.With<Port>(port, [&](Port& value) noexcept {
            value.emitterBinding.mode = mode;
            return value.emitterBinding.emitterName.TryAssign(emitter).IsOk();
        })) {
        return ObjectHandle{};
    }

    return port;
}

} // namespace

TEST(PlumePortIssue_Register) {
    IssueScene scene;
    REQUIRE(scene.ready);
    const PlumeTypeId type = IssuePortType(scene);
    REQUIRE(type.IsValid());
    const PlumePortClassDesc& original = PlumeFixtureIssuePortDesc();
    // 같은 서술 다시 등록은 같은 타입이다.
    auto again = PlumePortRegistry::Register(scene.env.types, original);
    REQUIRE(again);
    CHECK(again.Value() == type);
    // 찾기: 종류 셋, 없는 종류·포트 아닌 타입은 null.
    const PlumePortIssueKindDesc* error = PlumePortRegistry::FindIssueKind(type, 0);
    REQUIRE(error != nullptr);
    CHECK(error->severity == PlumePortIssueSeverity::Error);
    CHECK(error->fix != nullptr);
    CHECK(PlumePortRegistry::FindIssueKind(type, 2)->severity == PlumePortIssueSeverity::Info);
    CHECK(PlumePortRegistry::FindIssueKind(type, PlumeFixtureIssueUnknownKind) == nullptr);
    CHECK(PlumePortRegistry::FindIssueKind(PlumeTypes::Float, 0) == nullptr);

    // 테이블이나 수집 함수만 다른 서술은 AlreadyExists다(멱등 등록이 차이를 숨기지 않는다).
    PlumePortIssueKindDesc kinds[3] = {original.issueKinds[0], original.issueKinds[1],
                                       original.issueKinds[2]};
    PlumePortClassDesc copy = original;
    copy.issueKinds = Span<const PlumePortIssueKindDesc>(kinds, 3);
    CHECK(PlumePortRegistry::Register(scene.env.types, copy).Error() == ErrorCode::AlreadyExists);
    copy = original;
    copy.collectIssues =
        PlumePortRegistry::Find(PortTypeOf(TypeIdOf<ParticleReadPort>()))->collectIssues;
    REQUIRE(copy.collectIssues != nullptr);
    CHECK(PlumePortRegistry::Register(scene.env.types, copy).Error() == ErrorCode::AlreadyExists);

    // 검사 넷과 정도(InvalidArgument·Error 한 줄 — 등록하지 않는다).
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const auto rejected = [&](const PlumePortClassDesc& desc, StringView problem) noexcept {
        const uint32 before = logs.CountWith(LogLevel::Error, RejectTemplate, problem);
        auto registered = PlumePortRegistry::Register(scene.env.types, desc);
        return !registered && registered.Error() == ErrorCode::InvalidArgument &&
               logs.CountWith(LogLevel::Error, RejectTemplate, problem) == before + 1;
    };
    copy = original;
    copy.collectIssues = nullptr;
    CHECK(rejected(copy, "Port=PlumeFixtureIssuePort;Function=;Argument=;Problem=the issue kind "
                         "table and the issue collector must be given together;"));
    copy = original;
    copy.issueKinds = Span<const PlumePortIssueKindDesc>();
    CHECK(rejected(copy, "Port=PlumeFixtureIssuePort;Function=;Argument=;Problem=the issue kind "
                         "table and the issue collector must be given together;"));
    copy = original;
    copy.issueKinds = Span<const PlumePortIssueKindDesc>(kinds, 3);
    kinds[1].kind = 0;
    CHECK(rejected(copy, "Port=PlumeFixtureIssuePort;Function=;Argument=Plume.FixtureIssuePort."
                         "WarningSummary;Problem=the issue kind number is used twice;"));
    kinds[1].kind = 1;
    kinds[2].message.key = StringView();
    CHECK(rejected(copy, "Port=PlumeFixtureIssuePort;Function=;Argument=;Problem=an issue kind "
                         "text key is empty;"));
    kinds[2].message.key = "Plume.FixtureIssuePort.Info";
    kinds[2].severity = static_cast<PlumePortIssueSeverity>(3);
    CHECK(rejected(copy, "Port=PlumeFixtureIssuePort;Function=;Argument=Plume.FixtureIssuePort."
                         "InfoSummary;Problem=the issue severity is unknown;"));
}

TEST(PlumePortIssue_Collect) {
    IssueScene scene;
    REQUIRE(scene.ready);
    const PlumeTypeId type = IssuePortType(scene);
    REQUIRE(type.IsValid());
    const ObjectHandle holder = scene.NewAsset(SystemPackageId, TypeIdOf<PlumeSystem>());
    const ObjectHandle port = scene.New<PlumeFixtureIssuePort>(holder, "Issue");
    REQUIRE((!holder.IsNull() && !port.IsNull()));
    PlumeFixtureIssuePort* value = scene.At<PlumeFixtureIssuePort>(port);
    REQUIRE(value != nullptr);

    // 근원 없음·있음이 수집 함수에 닿고, portType을 채운다. 문제 없는 포트는 out 그대로.
    PlumeCompiledSystemData compiled;
    const uint32 source = AddSource(compiled, type, "Issue");
    const uint32 otherSource = AddSource(compiled, PortTypeOf(TypeIdOf<ParticleReadPort>()), "R");
    Array<PlumePortIssue> issues(TestAllocator());
    REQUIRE(PlumeCollectPortIssues(scene.Context(port, holder, nullptr), issues));
    CHECK(issues.IsEmpty());
    value->reportKind = 1;
    REQUIRE(PlumeCollectPortIssues(scene.Context(port, holder, nullptr), issues));
    CHECK(Same(issues, type, {{1, "none"}}));
    REQUIRE(PlumeCollectPortIssues(scene.Context(port, holder, &compiled, source), issues));
    CHECK(Same(issues, type, {{1, "none"}, {1, "source"}}));

    // 근원 검사: compiled 없이 근원, 범위 밖, 다른 포트 타입의 근원은 InvalidArgument(out 그대로).
    CHECK(PlumeCollectPortIssues(scene.Context(port, holder, nullptr, source), issues).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeCollectPortIssues(scene.Context(port, holder, &compiled, 7), issues).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeCollectPortIssues(scene.Context(port, holder, &compiled, otherSource), issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(PlumeCollectPortIssues(scene.Context(ObjectHandle{}, holder, nullptr), issues).Error() ==
          ErrorCode::InvalidArgument);
    // 포트가 아닌 객체는 NotFound다.
    CHECK(PlumeCollectPortIssues(scene.Context(holder, holder, nullptr), issues).Error() ==
          ErrorCode::NotFound);
    CHECK(issues.Size() == 2);

    // 수집 함수가 없는 포트(Other 시험 포트)는 아무것도 더하지 않는다.
    (void)PlumeEnsureFixturePorts();
    const ObjectHandle other = scene.New<PlumeFixtureOtherPort>(holder, "Other");
    REQUIRE(!other.IsNull());
    REQUIRE(PlumeCollectPortIssues(scene.Context(other, holder, nullptr), issues));
    CHECK(issues.Size() == 2);

    // 서술에 없는 kind: NotFound, Error 한 줄, 그 호출이 더한 문제(앞의 kind 1 포함)를 뺀다.
    value->reportUnknown = true;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const StringView unknownProperties = "Class=PlumeFixtureIssuePort;Kind=9;";
    const uint32 before = logs.CountWith(LogLevel::Error, UnknownKindTemplate, unknownProperties);
    CHECK(PlumeCollectPortIssues(scene.Context(port, holder, nullptr), issues).Error() ==
          ErrorCode::NotFound);
    CHECK(logs.CountWith(LogLevel::Error, UnknownKindTemplate, unknownProperties) == before + 1);
    CHECK(Same(issues, type, {{1, "none"}, {1, "source"}}));

    // 수집 함수 오류는 그대로 돌려주고 out에는 앞 문제까지 남는다.
    value->reportUnknown = false;
    value->failCollect = true;
    CHECK(PlumeCollectPortIssues(scene.Context(port, holder, nullptr), issues).Error() ==
          ErrorCode::Busy);
    REQUIRE(issues.Size() == 3);
    // 남은 문제도 포트 타입이 달려 글을 찾을 수 있다.
    CHECK(issues[2].portType == type);
    CHECK(PlumePortRegistry::FindIssueKind(issues[2].portType, issues[2].kind) != nullptr);

    // 고침: 종류 서술의 fix가 포트를 고친다.
    const PlumePortIssueKindDesc* error = PlumePortRegistry::FindIssueKind(type, 0);
    REQUIRE((error != nullptr && error->fix != nullptr));
    REQUIRE(error->fix(scene.Context(port, holder, nullptr), issues[0]));
    CHECK(scene.At<PlumeFixtureIssuePort>(port)->fixCount == 1);
}

TEST(PlumePortIssue_EmitterProperties) {
    IssueScene scene;
    REQUIRE(scene.ready);
    BindingRig rig(scene);
    REQUIRE(rig.made);
    const PlumeTypeId type = PortTypeOf(TypeIdOf<EmitterPropertiesPort>());
    REQUIRE(type.IsValid());
    using Kind = PlumeEmitterPropertiesIssueKind;
    const uint32 notFound = static_cast<uint32>(Kind::SourceEmitterNotFound);
    const auto issuesOf = [&](ObjectHandle port, ObjectHandle system, bool withSource,
                              Array<PlumePortIssue>& out) noexcept {
        if (!withSource) {
            return PlumeCollectPortIssues(scene.Context(port, system, nullptr), out).IsOk();
        }

        const uint32 source = AddSource(rig.compiled, type, "Properties");
        return PlumeCollectPortIssues(scene.Context(port, system, &rig.compiled, source), out)
            .IsOk();
    };

    for (const bool withSource : {false, true}) {
        // Other·없는 이름 → Warning 하나(detail 이름). 대소문자만 다른 이름은 찾는다.
        const ObjectHandle ghost =
            BindingPort<EmitterPropertiesPort>(scene, rig.system, withSource ? "GhostS" : "Ghost",
                                               PlumeEmitterBindingMode::Other, "Ghost");
        const ObjectHandle found =
            BindingPort<EmitterPropertiesPort>(scene, rig.system, withSource ? "FoundS" : "Found",
                                               PlumeEmitterBindingMode::Other, "c");
        const ObjectHandle empty = BindingPort<EmitterPropertiesPort>(
            scene, rig.system, withSource ? "EmptyS" : "Empty", PlumeEmitterBindingMode::Other, "");
        const ObjectHandle self =
            BindingPort<EmitterPropertiesPort>(scene, rig.system, withSource ? "SelfS" : "Self",
                                               PlumeEmitterBindingMode::Self, "Ghost");
        REQUIRE((!ghost.IsNull() && !found.IsNull() && !empty.IsNull() && !self.IsNull()));
        Array<PlumePortIssue> issues(TestAllocator());
        REQUIRE(issuesOf(ghost, rig.system, withSource, issues));
        CHECK(Same(issues, type, {{notFound, "Ghost"}}));
        issues.Clear();
        REQUIRE(issuesOf(empty, rig.system, withSource, issues));
        CHECK(Same(issues, type, {{notFound, ""}}));
        issues.Clear();
        REQUIRE(issuesOf(found, rig.system, withSource, issues));
        // Self는 보지 않는다(UE와 같다). 시스템이 없으면 아무것도 보지 않는다.
        REQUIRE(issuesOf(self, rig.system, withSource, issues));
        REQUIRE(PlumeCollectPortIssues(scene.Context(ghost, ObjectHandle{}, nullptr), issues));
        CHECK(issues.IsEmpty());
    }
}

TEST(PlumePortIssue_ParticleRead) {
    IssueScene scene;
    REQUIRE(scene.ready);
    BindingRig rig(scene);
    REQUIRE(rig.made);
    const PlumeTypeId type = PortTypeOf(TypeIdOf<ParticleReadPort>());
    REQUIRE(type.IsValid());
    using Kind = PlumeParticleReadIssueKind;
    const uint32 notFound = static_cast<uint32>(Kind::SourceEmitterNotFound);
    const uint32 mismatch = static_cast<uint32>(Kind::AttributeTypeMismatch);
    const uint32 missing = static_cast<uint32>(Kind::AttributeMissing);
    const uint32 needsIds = static_cast<uint32>(Kind::NeedsPersistentIds);
    PlumeCompiledSystemData& compiled = rig.compiled;
    PlumeCompiledScriptData& spawn = compiled.systemSpawn;
    PlumeCompiledScriptData& update = compiled.systemUpdate;

    // 근원 0(A를 읽음): 맞는 속성, 타입 불일치, 없는 속성(두 스크립트·두 함수 — 같은 함수 두
    // 호출은 하나), 빈 속성 값, 값 타입 없는 함수, 영속 ID 함수.
    const uint32 readA = AddSource(compiled, type, "ReadA");
    const uint16 spawnA = AddElement(spawn, readA);
    const uint16 updateA = AddElement(update, readA);
    AddRead(spawn, spawnA, read_names::GetFloatByIndex, "Age");
    AddRead(spawn, spawnA, read_names::GetIntByIndex, "Age");
    AddRead(spawn, spawnA, read_names::GetFloatByIndex, "Missing");
    AddRead(update, updateA, read_names::GetFloatByIndex, "Missing");
    AddRead(update, updateA, read_names::GetVectorByIndex, "Missing");
    AddRead(update, updateA, read_names::GetFloatByIndex, StringView(), true);
    AddRead(update, updateA, read_names::GetNumParticles, "Missing");
    AddRead(update, updateA, read_names::GetIdAtSpawnIndex);
    // 근원 1(A의 속성만 — 근원 0이 A를 영속 ID로 읽어도 이 근원에는 영속 ID 문제가 없다, PUD416).
    const uint32 onlyAttributes = AddSource(compiled, type, "OnlyAttributes");
    AddRead(update, AddElement(update, onlyAttributes), read_names::GetFloatByIndex, "Age");
    // 근원 2(꺼진 B의 없는 속성 — layout이 없어 속성 항목을 보지 않는다).
    const uint32 readB = AddSource(compiled, type, "ReadB");
    AddRead(update, AddElement(update, readB), read_names::GetFloatByIndex, "Missing");
    // 근원 3·4: 같은 모듈 원본 포트를 Self로 쓰는 원소 둘(origin 원소의 sourceEmitter가 C·빈 글).
    const uint32 selfC = AddSource(compiled, type, "SelfC", 1, -1);
    const uint32 selfNone = AddSource(compiled, type, "SelfNone", 1, -1);
    compiled.portSources[selfC].element = AddElement(update, selfC, "C");
    compiled.portSources[selfNone].element = AddElement(update, selfNone);
    AddRead(update, static_cast<uint16>(compiled.portSources[selfC].element),
            read_names::GetFloatByIndex, "Missing");
    // 근원 5: 같은 원본 포트를 Self로 쓰는 셋째 원소(origin B — 꺼져 있어 속성 항목이 없다. C로
    // 풀렸다면 속성 없음이 났을 것이다).
    const uint32 selfB = AddSource(compiled, type, "SelfB", 1, -1);
    compiled.portSources[selfB].element = AddElement(update, selfB, "B");
    AddRead(update, static_cast<uint16>(compiled.portSources[selfB].element),
            read_names::GetFloatByIndex, "Missing");

    const ObjectHandle portA =
        BindingPort<ParticleReadPort>(scene, rig.system, "A", PlumeEmitterBindingMode::Other, "a");
    const ObjectHandle portB =
        BindingPort<ParticleReadPort>(scene, rig.system, "B", PlumeEmitterBindingMode::Other, "B");
    const ObjectHandle ghost = BindingPort<ParticleReadPort>(
        scene, rig.system, "Ghost", PlumeEmitterBindingMode::Other, "Ghost");
    const ObjectHandle self =
        BindingPort<ParticleReadPort>(scene, rig.system, "Self", PlumeEmitterBindingMode::Self, "");
    REQUIRE((!portA.IsNull() && !portB.IsNull() && !ghost.IsNull() && !self.IsNull()));
    Array<PlumePortIssue> issues(TestAllocator());
    const auto collect = [&](ObjectHandle port, ObjectHandle system,
                             uint32 source) noexcept -> Array<PlumePortIssue>& {
        issues.Clear();
        const PlumeCompiledSystemData* data =
            source == PlumePortIssueNoSource ? nullptr : &compiled;
        Need(PlumeCollectPortIssues(scene.Context(port, system, data, source), issues).IsOk(),
             "collect failed");
        return issues;
    };

    CHECK(Same(collect(portA, rig.system, readA), type,
               {{mismatch, "\"Age\", \"Get Int By Index\""},
                {missing, "\"Missing\", \"Get Float By Index\""},
                {missing, "\"Missing\", \"Get Vector By Index\""},
                {missing, "\"\", \"Get Float By Index\""},
                {needsIds, "A"}}));
    CHECK(collect(portA, rig.system, onlyAttributes).IsEmpty());
    CHECK(collect(portB, rig.system, readB).IsEmpty());
    // Self는 근원마다 풀린다(C의 속성 없음, 빈 origin 이름은 "Self" 원천 없음).
    CHECK(Same(collect(self, rig.system, selfC), type,
               {{missing, "\"Missing\", \"Get Float By Index\""}}));
    CHECK(Same(collect(self, rig.system, selfNone), type, {{notFound, "Self"}}));
    CHECK(collect(self, rig.system, selfB).IsEmpty());
    // 근원 없음: Other 이름만 본다(속성·영속 ID 항목 없음), Self는 판정하지 않는다.
    CHECK(collect(portA, rig.system, PlumePortIssueNoSource).IsEmpty());
    CHECK(Same(collect(ghost, rig.system, PlumePortIssueNoSource), type, {{notFound, "Ghost"}}));
    CHECK(collect(self, rig.system, PlumePortIssueNoSource).IsEmpty());
    // 근원이 있는 Other 못 풂, 시스템 없음.
    CHECK(Same(collect(ghost, rig.system, readA), type, {{notFound, "Ghost"}}));
    CHECK(collect(portA, ObjectHandle{}, readA).IsEmpty());

    // 컴파일 뒤 시스템 slot이 바뀌면(그 자리 slot id가 컴파일 결과 이미터 id와 다름) 영속 ID 항목은
    // 보지 않고, 고침은 다른 이미터 판을 바꾸지 않고 NotFound다(9.23.3절 3).
    const PlumePortIssueKindDesc* kind = PlumePortRegistry::FindIssueKind(type, needsIds);
    REQUIRE((kind != nullptr && kind->fix != nullptr));
    const PlumePortIssue staleIssue = Move(collect(portA, rig.system, readA).Last());
    const Guid compiledId = compiled.emitters[0].id;
    compiled.emitters[0].id = Guid{0x50553848u, 0x99u};
    CHECK(collect(portA, rig.system, readA).Size() == 4);
    CHECK(kind->fix(scene.Context(portA, rig.system, &compiled, readA), staleIssue).Error() ==
          ErrorCode::NotFound);
    CHECK(!scene.At<PlumeEmitterVersion>(rig.versionA)->persistentIds);
    compiled.emitters[0].id = compiledId;
    // 고침도 문맥을 검사한다(편집기가 바로 부른다): 근원이 있는데 컴파일 결과가 없거나 범위 밖.
    CHECK(kind->fix(scene.Context(portA, rig.system, nullptr, readA), staleIssue).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(kind->fix(scene.Context(portA, rig.system, &compiled,
                                  static_cast<uint32>(compiled.portSources.Size())),
                    staleIssue)
              .Error() == ErrorCode::InvalidArgument);

    // 고침: A 판의 persistentIds를 켜고, 다시 모으면 영속 ID 문제가 없다.
    collect(portA, rig.system, readA);
    REQUIRE(kind->fix(scene.Context(portA, rig.system, &compiled, readA), issues.Last()));
    CHECK(scene.At<PlumeEmitterVersion>(rig.versionA)->persistentIds);
    CHECK(!scene.At<PlumeEmitterVersion>(rig.versionB)->persistentIds);
    CHECK(collect(portA, rig.system, readA).Size() == 4);
    // 풀 수 없는 원천의 고침은 NotFound다.
    CHECK(kind->fix(scene.Context(ghost, rig.system, &compiled, readA), issues[0]).Error() ==
          ErrorCode::NotFound);
}

TEST(PlumePortIssue_KindText) {
    // Plume 모듈 포트(와 시험 포트)의 종류 서술: 키·원문이 비지 않고, 한 포트 안에서 키가 겹치지
    // 않는다. 본문·요약이 {0} 아닌 자리 표시를 쓰지 않는다. EnginePlume 메시 포트 몫은
    // EnginePlume*MeshIssue_CollectAndFix가 본다.
    IssueScene scene;
    REQUIRE(scene.ready);
    (void)IssuePortType(scene);
    usize withIssues = 0;
    for (const TypeId objectType :
         {TypeIdOf<SpriteRendererInfoPort>(), TypeIdOf<MeshRendererInfoPort>(),
          TypeIdOf<EmitterPropertiesPort>(), TypeIdOf<ParticleReadPort>(),
          TypeIdOf<PlumeFixtureIssuePort>()}) {
        const PlumeTypeId type = PortTypeOf(objectType);
        REQUIRE(type.IsValid());
        const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
        REQUIRE(desc != nullptr);
        withIssues += desc->issueKinds.IsEmpty() ? 0 : 1;
        for (usize index = 0; index < desc->issueKinds.Size(); ++index) {
            const PlumePortIssueKindDesc& kind = desc->issueKinds[index];
            CHECK((!kind.summary.key.IsEmpty() && !kind.message.key.IsEmpty() &&
                   !kind.summary.source.IsEmpty() && !kind.message.source.IsEmpty()));
            CHECK((OnlyDetailPlaceholder(kind.summary.source) &&
                   OnlyDetailPlaceholder(kind.message.source)));
            CHECK(kind.summary.key != kind.message.key);
            for (usize other = 0; other < index; ++other) {
                CHECK(desc->issueKinds[other].summary.key != kind.summary.key);
                CHECK(desc->issueKinds[other].message.key != kind.message.key);
            }
        }
    }

    CHECK(withIssues == 5);
}

} // namespace plume_port_issue_tests_file

#endif
