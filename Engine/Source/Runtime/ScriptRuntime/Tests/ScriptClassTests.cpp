#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/FunctionCall.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2d2b(Docs/Design/ScriptRuntime/README.ko.md 10절 — 클래스 등록)의 시험이다:
// Sparks 클래스를 엔진 클래스(CallTarget — 함수가 있는 리플렉션 클래스) 아래 런타임 타입으로
// 등록하고(스키마 필드· flag·기반·도구 이름, 파생 Sparks 클래스), 엔진 생성이 캡처 초기값으로
// instance를 붙이며, 엔진 경로 읽기·쓰기와 VM 쓰기가 같은 저장소를 보고, VM 쓰기는
// FlushFieldWrites가 통지·변경 표지로 알리고, 객체 필드는 대상 타입만 받으며, 소멸·해제 순서를
// 지키고, 지원하지 않는 형식·ID 없는 클래스는 사유와 함께 거부하고 되돌린다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::Node;
namespace script_class_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Amount", "id": @{CallTarget.total}, "type": "int32", "access": "readWrite" } ] },
{ "name": "IFixtureRanked", "id": @{IFixtureRanked}, "kind": "interface" },
{ "name": "ScoreKeeper", "id": @{ScoreKeeper}, "kind": "object", "interfaces": [ "IFixtureRanked" ] }
] })";

constexpr StringView Program = R"(open class Score : CallTarget {
    @save var Points: int = 5;
    @edit var Title = "start";
    var Scratch: int32 = 2;
    var Friend: CallTarget?;
    let Fixed = 3;

    fn Bump() {
        Points = Points + 1;
    }

    fn Retitle() {
        Title = "next";
    }
}

class Bonus : Score {
    @edit var Extra = 1.5;
}

class Chain : CallTarget {
    var Next: Chain?;
    var Peer: Later?;
}

class Later : CallTarget {
    var Back: Chain?;
}
)";

constexpr TypeId ScoreType{0, 0x101};
constexpr TypeId BonusType{0, 0x102};
constexpr Guid PointsId{0, 0x201};
constexpr Guid TitleId{0, 0x202};
constexpr Guid ScratchId{0, 0x203};
constexpr Guid FriendId{0, 0x204};
constexpr Guid FixedId{0, 0x205};
constexpr Guid ExtraId{0, 0x206};
constexpr TypeId ChainType{0, 0x103};
constexpr TypeId LaterType{0, 0x104};
constexpr Guid NextId{0, 0x207};
constexpr Guid PeerId{0, 0x208};
constexpr Guid BackId{0, 0x20a};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Score", "id": "00000000000000000000000000000101", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Bonus", "id": "00000000000000000000000000000102", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Points", "id": "00000000000000000000000000000201", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Title", "id": "00000000000000000000000000000202", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Scratch", "id": "00000000000000000000000000000203", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Friend", "id": "00000000000000000000000000000204", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Fixed", "id": "00000000000000000000000000000205", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bonus.Extra", "id": "00000000000000000000000000000206", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Chain", "id": "00000000000000000000000000000103", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Later", "id": "00000000000000000000000000000104", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Chain.Next", "id": "00000000000000000000000000000207", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Chain.Peer", "id": "00000000000000000000000000000208", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Later.Back", "id": "0000000000000000000000000000020a", "aliases": [], "retired": false }
] })json";

constexpr uint32 Flag(FieldFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

Result<void> Read(ObjectRegistry& registry, ObjectHandle object, Guid id,
                  FieldValue& out) noexcept {
    const PathStep step{id};
    return PathRead(registry, registry.OwnerAccess(), object,
                    PropertyPath{Span<const PathStep>(&step, 1)}, out);
}

Result<void> Write(ObjectRegistry& registry, ObjectHandle object, Guid id,
                   const FieldValue& value) noexcept {
    const PathStep step{id};
    return PathWrite(registry, registry.OwnerAccess(), object,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
}

// 도구 이름 색인에 없는 interface의 ID다.
const NamedTypeId Named[] = {{"IFixtureRanked", GeneratedType<IFixtureRanked>::Id()}};

// 쓰기가 성공했는지다(실패면 오류 이름을 남긴다 — CHECK는 식만 보인다).
bool Wrote(const Result<void>& written) noexcept {
    return written || FailWith("write", ErrorCodeName(written.Error()));
}

// 등록할 fixture·schema·모듈의 묶음이다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;

    bool Prepare() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Named, SchemaText, schema)) {
            return false;
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        return module != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }
};

} // namespace

// 등록·생성·엔진 경로와 VM의 같은 저장소·통지·대상 타입·소멸·해제 순서.
TEST(ScriptClass_RegistersAndAttachesInstances) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.module);
    {
        ObjectRegistry registry(allocator, scene.types, {0x5343, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith("register", reason.View());
        }

        REQUIRE(registered);
        CHECK(reason.View() == StringView());
        CHECK(runtime.ClassCount() == 4);

        // 스키마: 기반 필드 + 스크립트 필드, flag 대응, 객체 필드의 대상, 기반·도구 이름.
        {
            auto score = scene.types.Acquire(ScoreType);
            auto bonus = scene.types.Acquire(BonusType);
            auto base = scene.types.Acquire(TypeIdOf<CallTarget>());
            REQUIRE(score);
            REQUIRE(bonus);
            REQUIRE(base);
            CHECK(score.Value().Schema().baseType == TypeIdOf<CallTarget>());
            CHECK(bonus.Value().Schema().baseType == ScoreType);
            CHECK(score.Value().Schema().fields.Size() == base.Value().Schema().fields.Size() + 5);
            CHECK(bonus.Value().Schema().fields.Size() == score.Value().Schema().fields.Size() + 1);
            CHECK(score.Value().Schema().functions.IsEmpty());
            const StringView tool(score.Value().Schema().toolName.Data(),
                                  score.Value().Schema().toolName.Size());
            CHECK(tool.EndsWith(".Score"));
            CHECK(IsTypeToolName(score.Value().Schema().toolName));
            const FieldSchema* points = FieldOf(score.Value(), PointsId);
            const FieldSchema* title = FieldOf(score.Value(), TitleId);
            const FieldSchema* scratch = FieldOf(score.Value(), ScratchId);
            const FieldSchema* friendField = FieldOf(score.Value(), FriendId);
            const FieldSchema* fixed = FieldOf(score.Value(), FixedId);
            REQUIRE(points);
            REQUIRE(title);
            REQUIRE(scratch);
            REQUIRE(friendField);
            REQUIRE(fixed);
            // Sparks 노출 표지: `var`는 ScriptWritable, `let`은 ScriptReadOnly(10장 g-D3).
            CHECK(points->flags == (Flag(FieldFlags::Notify) | Flag(FieldFlags::SaveGame) |
                                    Flag(FieldFlags::ScriptWritable)));
            CHECK(points->value.kind == ValueKind::Int64);
            CHECK(title->flags == (Flag(FieldFlags::Notify) | Flag(FieldFlags::ScriptWritable)));
            CHECK(title->value.kind == ValueKind::Utf8String);
            CHECK(scratch->flags == (Flag(FieldFlags::Notify) | Flag(FieldFlags::Transient) |
                                     Flag(FieldFlags::ScriptWritable)));
            CHECK(scratch->value.kind == ValueKind::Int32);
            CHECK(fixed->flags == (Flag(FieldFlags::Notify) | Flag(FieldFlags::Transient) |
                                   Flag(FieldFlags::ReadOnly) | Flag(FieldFlags::ScriptReadOnly)));
            CHECK(friendField->value.kind == ValueKind::WeakObjectReference);
            CHECK(friendField->value.type == TypeIdOf<CallTarget>());
            CHECK(FieldOf(bonus.Value(), PointsId) != nullptr);
            CHECK(FieldOf(bonus.Value(), ExtraId) != nullptr);

            // 자기 참조·같은 모듈 뒤 클래스·상호 참조(등록 전 Sparks 대상도 받는다).
            auto chain = scene.types.Acquire(ChainType);
            auto later = scene.types.Acquire(LaterType);
            REQUIRE(chain);
            REQUIRE(later);
            CHECK(FieldOf(chain.Value(), NextId)->value.type == ChainType);
            CHECK(FieldOf(chain.Value(), PeerId)->value.type == LaterType);
            CHECK(FieldOf(later.Value(), BackId)->value.type == ChainType);
        }

        // 다른 모듈이 등록된 Sparks class 필드를 묶는 경우(10장 g-D4): `let`은 생성 쓰기만 받고
        // 일반 쓰기는 거부, `var`는 쓰기를 받는다.
        {
            ScriptHost host(allocator, registry, access);
            struct Case {
                Guid field;
                StringView descriptor;
                bool written;
                bool initialized;
                bool accepted;
            };
            const Case cases[] = {
                {FixedId, ">i64", false, false, true},
                {FixedId, ">i64", false, true, true},
                {FixedId, ">i64", true, false, false},
                {ScratchId, ">i32", true, false, true},
            };
            for (const Case& entry : cases) {
                sparks::VmBindRequest request;
                request.kind = sparks::BytecodeRefKind::Field;
                request.owner = sparks::BytecodeStableId{ScoreType.high, ScoreType.low};
                request.name = "Score.Member";
                request.descriptor = entry.descriptor;
                request.id = sparks::BytecodeStableId{entry.field.high, entry.field.low};
                request.written = entry.written;
                request.initialized = entry.initialized;
                StringBuilder<256> why(allocator);
                auto bound = host.Bind(request, why);
                if (bound.IsOk() != entry.accepted) {
                    FailWith("bind", why.View());
                }

                CHECK(bound.IsOk() == entry.accepted);
                if (!entry.accepted) {
                    CHECK(why.View().Find("read-only to scripts",
                                          StringComparison::CaseSensitive) != StringView::NotFound);
                }
            }
        }

        {
            auto score = registry.NewObject<CallTarget>(access, ScoreType, {}, {});
            auto bonus = registry.NewObject<CallTarget>(access, BonusType, {}, {});
            auto other = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            auto node = registry.NewObject<Node>(access, TypeIdOf<Node>(), {}, {});
            REQUIRE(score);
            REQUIRE(bonus);
            REQUIRE(other);
            REQUIRE(node);
            CHECK(runtime.Session().AttachedCount() == 2);
            const ObjectHandle scoreHandle = score.Value().Handle();
            const ObjectHandle bonusHandle = bonus.Value().Handle();

            // 생성: 캡처 초기값을 엔진 경로로 읽는다(기반 Sparks 필드 포함).
            FieldValue value(allocator);
            REQUIRE(Read(registry, scoreHandle, PointsId, value));
            CHECK(value.signedInteger == 5);
            REQUIRE(Read(registry, scoreHandle, TitleId, value));
            CHECK(value.string.View() == StringView("start"));
            REQUIRE(Read(registry, bonusHandle, PointsId, value));
            CHECK(value.signedInteger == 5);
            REQUIRE(Read(registry, bonusHandle, ExtraId, value));
            CHECK(value.float64 == 1.5);
            REQUIRE(Read(registry, scoreHandle, FriendId, value));
            CHECK(value.reference.IsNull());
            REQUIRE(runtime.Initialize(scoreHandle));

            // 엔진 쓰기 → VM 읽기·쓰기 → 엔진 읽기(같은 저장소).
            FieldValue nine(allocator);
            nine.kind = ValueKind::Int64;
            nine.signedInteger = 9;
            REQUIRE(Write(registry, scoreHandle, PointsId, nine));
            const uint32 instance =
                runtime.Session().Find(runtime.Host().ToVm(scoreHandle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);

            // VM 쓰기는 FlushFieldWrites가 알린다(그 전에는 통지·변경 표지가 없다).
            uint32 changes = 0;
            auto subscribed = registry.TrySubscribe(
                access, scoreHandle, NotifyTarget{PointsId},
                FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++changes; }));
            REQUIRE(subscribed);
            const uint64 before = registry.MutationStamp(access, scoreHandle).Value();
            auto bumped = runtime.Session().Call(
                instance, *linked.Value(), FunctionNamed(*scene.module, "Score.Bump"), {}, {}, {});
            REQUIRE(bumped);
            CHECK(bumped.Value().outcome == sparks::VmOutcome::Returned);
            CHECK(changes == 0);
            runtime.FlushFieldWrites();
            CHECK(changes == 1);
            CHECK(registry.MutationStamp(access, scoreHandle).Value() > before);
            REQUIRE(Read(registry, scoreHandle, PointsId, value));
            CHECK(value.signedInteger == 10);
            runtime.FlushFieldWrites();
            CHECK(changes == 1);

            // 문자열: 엔진 쓰기와 VM 쓰기.
            FieldValue edited(allocator);
            edited.kind = ValueKind::Utf8String;
            REQUIRE(edited.string.TryAssign("edited"));
            REQUIRE(Write(registry, scoreHandle, TitleId, edited));
            REQUIRE(Read(registry, scoreHandle, TitleId, value));
            CHECK(value.string.View() == StringView("edited"));
            REQUIRE(runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*scene.module, "Score.Retitle"), {}, {},
                                           {}));
            runtime.FlushFieldWrites();
            REQUIRE(Read(registry, scoreHandle, TitleId, value));
            CHECK(value.string.View() == StringView("next"));

            // 객체 필드는 대상 타입(CallTarget)만 받는다.
            FieldValue friendValue(allocator);
            friendValue.kind = ValueKind::WeakObjectReference;
            friendValue.reference = other.Value().Handle();
            REQUIRE(Write(registry, scoreHandle, FriendId, friendValue));
            REQUIRE(Read(registry, scoreHandle, FriendId, value));
            CHECK(value.reference == other.Value().Handle());
            friendValue.reference = node.Value().Handle();
            CHECK(!Write(registry, scoreHandle, FriendId, friendValue));

            // 자기 참조 필드에 같은 클래스 객체를 쓴다(Ref 필드만 있는 instance).
            auto chain = registry.NewObject<CallTarget>(access, ChainType, {}, {});
            REQUIRE(chain);
            friendValue.reference = chain.Value().Handle();
            CHECK(Wrote(Write(registry, chain.Value().Handle(), NextId, friendValue)));

            // 엔진 경로 문자열 쓰기도 instance 메모리 예산을 지킨다.
            sparks::VmSessionBudgets budgets = runtime.Session().Budgets();
            sparks::VmSessionBudgets tight = budgets;
            tight.instanceMemory = 8;
            REQUIRE(runtime.Session().SetBudgets(tight));
            FieldValue longText(allocator);
            longText.kind = ValueKind::Utf8String;
            REQUIRE(longText.string.TryAssign("much longer than the budget"));
            CHECK(Write(registry, scoreHandle, TitleId, longText).Error() ==
                  ErrorCode::CapacityExceeded);
            REQUIRE(runtime.Session().SetBudgets(budgets));

            // 엔진 함수는 Sparks 객체에도 그대로다(함수 표는 기반에서 찾는다).
            auto add = scene.types.FindFunctionByName(ScoreType, "Add");
            REQUIRE(add);
            FunctionCall call(allocator, Move(add.Value()));
            REQUIRE(call.Prepare());
            FieldValue three(allocator);
            three.kind = ValueKind::Int32;
            three.signedInteger = 3;
            REQUIRE(call.SetArgument(registry, access, 0, three));
            REQUIRE(call.Invoke(registry, access, scoreHandle));

            // 객체가 남아 있으면 타입 해제는 Busy다.
            // 객체가 없는 파생(Later)은 해제되고 객체가 남은 타입에서 멈춘다.
            CHECK(runtime.UnregisterClasses().Error() == ErrorCode::Busy);
            CHECK(runtime.ClassCount() == 3);

            // VM 쓰기 뒤 Flush 전에 회수된 객체는 건너뛴다.
            const uint32 bonusInstance =
                runtime.Session().Find(runtime.Host().ToVm(bonusHandle).Value());
            REQUIRE(runtime.Session().Call(bonusInstance, *linked.Value(),
                                           FunctionNamed(*scene.module, "Score.Bump"), {}, {}, {}));
            REQUIRE(registry.RequestDestroy(access, bonusHandle));
            bonus.Value().Reset();
            REQUIRE(registry.Collect(access));
            CHECK(runtime.Session().AttachedCount() == 2); // score·chain
            runtime.FlushFieldWrites();
        }

        // 종료 순서: 객체 회수(release) → 타입 해제 → runtime.
        REQUIRE(registry.Shutdown(access));
        CHECK(runtime.Session().AttachedCount() == 0);
        REQUIRE(runtime.UnregisterClasses());
        CHECK(runtime.ClassCount() == 0);
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 클래스 기본값 레코드와 첫 Initialize의 대조(SR-D13), 그래프 저장·로드 왕복과 차이 저장(EI2d3).
TEST(ScriptClass_DefaultsRecordAndGraphRoundTrip) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x5343, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            // 캡처한 클래스는 레코드가 있다(스크립트 필드 값은 캡처에서 온다).
            auto lease = scene.types.Acquire(ScoreType);
            REQUIRE(lease);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            // 레코드 대조는 등록 끝의 탐침이 했다(탐침은 회수됐다). Initialize는 대조하지 않으므로
            // spawn 전에 값이 바뀐(override) 객체도 정상이다.
            CHECK(runtime.Session().AttachedCount() == 0);
            auto fresh = registry.NewObject<CallTarget>(access, ScoreType, {}, {});
            REQUIRE(fresh);
            REQUIRE(runtime.Initialize(fresh.Value().Handle()));
            auto bonus = registry.NewObject<CallTarget>(access, BonusType, {}, {});
            REQUIRE(bonus);
            FieldValue changed(allocator);
            changed.kind = ValueKind::Int64;
            changed.signedInteger = 77;
            REQUIRE(Write(registry, bonus.Value().Handle(), PointsId, changed));
            REQUIRE(runtime.Initialize(bonus.Value().Handle()));
            bool differs = false;
            {
                // 같은 대조를 직접 보면 바뀐 스크립트 필드가 레코드와 다르다(필드 로그).
                Array<PropertyPathBuffer> diff(allocator);
                REQUIRE(
                    FindChangedFields(registry, access, bonus.Value().Handle(), allocator, diff));
                for (const PropertyPathBuffer& path : diff) {
                    differs = differs || path.steps[0].fieldId == PointsId;
                }
            }

            CHECK(differs);

            // Transient 스크립트 필드(`@edit`·`@save` 없음)는 저장되지 않아 로드 뒤 캡처 값이다.
            FieldValue scratch(allocator);
            scratch.kind = ValueKind::Int32;
            scratch.signedInteger = 99;
            REQUIRE(Write(registry, fresh.Value().Handle(), ScratchId, scratch));

            // 그래프 왕복: 저장한 스크립트 필드가 같은 Registry의 새 객체로 돌아온다(attach 뒤
            // staged decode).
            FieldValue points(allocator);
            points.kind = ValueKind::Int64;
            points.signedInteger = 42;
            FieldValue title(allocator);
            title.kind = ValueKind::Utf8String;
            REQUIRE(title.string.TryAssign("saved"));
            REQUIRE(Write(registry, fresh.Value().Handle(), PointsId, points));
            REQUIRE(Write(registry, fresh.Value().Handle(), TitleId, title));
            auto bytes = SaveObjectGraph(allocator, registry, access, fresh.Value().Handle());
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, scene.types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                CHECK(copy != fresh.Value().Handle());
                FieldValue value(allocator);
                REQUIRE(Read(registry, copy, PointsId, value));
                CHECK(value.signedInteger == 42);
                REQUIRE(Read(registry, copy, TitleId, value));
                CHECK(value.string.View() == StringView("saved"));
                REQUIRE(Read(registry, copy, ScratchId, value));
                CHECK(value.signedInteger == 2);
                CHECK(runtime.Session().AttachedCount() == 3);
            }

            // 차이 저장: 레코드와 같은 스크립트 필드는 빠진다.
            auto plain = registry.NewObject<CallTarget>(access, ScoreType, {}, {});
            REQUIRE(plain);
            ObjectGraphSaveOptions options;
            options.baseline = GraphBaseline::Editor;
            auto plainBytes =
                SaveObjectGraph(allocator, registry, access, plain.Value().Handle(), options);
            auto changedBytes =
                SaveObjectGraph(allocator, registry, access, fresh.Value().Handle(), options);
            REQUIRE(plainBytes);
            REQUIRE(changedBytes);
            CHECK(changedBytes.Value().Size() > plainBytes.Value().Size());
        }

        // 캡처할 수 없는 클래스(NeedsInit — `$init`이 로그를 남기는 손 bytecode 모사)는 레코드가
        // 없고(ExternalDefaults), 객체는 0 값으로 붙어 Initialize가 `$init`을 돈다. 전부 저장
        // 왕복이다.
        Compiled noisy(allocator);
        const sparks::BytecodeModule* noisyModule = noisy.Build(
            scene.schema.View(),
            "class Noisy : CallTarget {\n    @save var Level = 4;\n}\n\nfn LogInit(owner: "
            "CallTarget?) {\n    if (owner == null || owner != null) {\n        "
            "Log.Info(\"init\");\n"
            "    }\n}\n",
            "Noisy.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Noisy.Noisy", "id": "00000000000000000000000000000401", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Noisy.Noisy.Level", "id": "00000000000000000000000000000402", "aliases": [], "retired": false }
] })json");
        CHECK(noisy.FirstDiagnostic() == StringView());
        REQUIRE(noisyModule);
        auto& noisyClasses = const_cast<sparks::BytecodeModule*>(noisyModule)->classes;
        noisyClasses[ClassNamed(*noisyModule, "Noisy")].initializer =
            FunctionNamed(*noisyModule, "LogInit");
        auto noisyLinked = runtime.AddModule(*noisyModule, reason);
        REQUIRE(noisyLinked);
        REQUIRE(runtime.RegisterClasses(*noisyLinked.Value(), reason));
        constexpr TypeId NoisyType{0, 0x401};
        constexpr Guid LevelId{0, 0x402};
        {
            auto lease = scene.types.Acquire(NoisyType);
            REQUIRE(lease);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::WithoutRecord);
            CHECK(status.Value().diagnostic.reason == ClassDefaultsReason::ExternalDefaults);
        }

        {
            auto object = registry.NewObject<CallTarget>(access, NoisyType, {}, {});
            REQUIRE(object);
            FieldValue value(allocator);
            REQUIRE(Read(registry, object.Value().Handle(), LevelId, value));
            CHECK(value.signedInteger == 0);
            auto ran = runtime.Initialize(object.Value().Handle());
            REQUIRE(ran);
            CHECK(ran.Value().outcome == sparks::VmOutcome::Returned);
            CHECK(ran.Value().steps > 0);
            FieldValue level(allocator);
            level.kind = ValueKind::Int64;
            level.signedInteger = 5;
            REQUIRE(Write(registry, object.Value().Handle(), LevelId, level));
            auto bytes = SaveObjectGraph(allocator, registry, access, object.Value().Handle());
            REQUIRE(bytes);
            auto loaded =
                LoadObjectGraph(allocator, registry, scene.types, access, bytes.Value().View());
            REQUIRE(loaded);
            REQUIRE(Read(registry, loaded.Value().Handle(), LevelId, value));
            CHECK(value.signedInteger == 5);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 지원하지 않는 형식·ID 없는 클래스는 사유와 함께 거부하고, 같은 호출이 등록한 것을 되돌린다.
TEST(ScriptClass_RefusesAndRollsBack) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x5343, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        struct Case {
            StringView file;
            StringView program;
            StringView manifest;
            ErrorCode error;
            StringView expected;
        };
        // 앞 클래스(Fine)는 등록되지만 뒤 클래스(Bad)가 거부되어 되돌린다.
        const Case cases[] = {
            {"Mixed.spark",
             "class Fine : CallTarget {\n    var A = 1;\n}\n\nclass Bad : CallTarget {\n    var "
             "Items: Array<Array<int>> = [];\n}\n",
             R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Mixed.Fine", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Mixed.Bad", "id": "00000000000000000000000000000302", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Mixed.Fine.A", "id": "00000000000000000000000000000303", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Mixed.Bad.Items", "id": "00000000000000000000000000000304", "aliases": [], "retired": false }
] })json",
             ErrorCode::Unsupported, "nested containers have no engine field type"},
            {"Pending.spark", "class Pending : CallTarget {\n    var A = 1;\n}\n", StringView(),
             ErrorCode::InvalidArgument, "has no stable TypeId"},
        };
        // 모듈은 runtime보다 오래 산다(AddModule 계약) — 컴파일 결과를 반복 밖에서 쥔다.
        Compiled mixed(allocator);
        Compiled pending(allocator);
        Compiled* compilers[] = {&mixed, &pending};
        for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            const Case& entry = cases[index];
            Compiled& compiled = *compilers[index];
            const sparks::BytecodeModule* module =
                compiled.Build(scene.schema.View(), entry.program, entry.file, entry.manifest);
            CHECK(compiled.FirstDiagnostic() == StringView());
            REQUIRE(module);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            if (!linked) {
                FailWith("link", reason.View());
            }

            REQUIRE(linked);
            CHECK(runtime.RegisterClasses(*linked.Value(), reason).Error() == entry.error);
            CHECK(reason.View().Find(entry.expected, StringComparison::CaseSensitive) !=
                  StringView::NotFound);
            CHECK(runtime.ClassCount() == 0);
            CHECK(!scene.types.Acquire(TypeId{0, 0x301}));
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

} // namespace script_class_tests_file
