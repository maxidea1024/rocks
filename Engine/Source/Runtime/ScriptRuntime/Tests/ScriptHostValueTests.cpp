#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/IntegerWidthFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2c2 값 대응(Docs/Design/ScriptRuntime/README.ko.md SR-D6·8절)의 경계 시험이다:
// 정수 폭별 최솟값·최댓값(부호·0 확장), int64 최댓값을 넘는 u64, Float32 반올림, Hidden 열거자를 뺀
// case 번호의 양방향 변환·이름과 Hidden 값 읽기의 계약 위반, 죽은 객체 Ref 인자·필드 값의 null,
// interface 함수 호출(주인이 interface TypeId)과 interface `as?`, 실패한 모듈 추가의 묶음 되돌림.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::Bias;
using reflection_fixture::CallTarget;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::IntegerWidthFields;
using reflection_fixture::Node;
using reflection_fixture::ScoreKeeper;
using reflection_fixture::ScriptEnumTarget;
using reflection_fixture::ScriptGrade;
namespace script_host_value_tests_file {

namespace {

constexpr usize SchemaBytes = 8192;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "TextureGroup", "id": @{TextureGroup}, "kind": "enum", "cases": [ "World", "EightBitData" ] },
{ "name": "Bias", "id": @{Bias}, "kind": "enum", "cases": [ "Low", "Zero", "High" ] },
{ "name": "Node", "id": @{Node}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Enabled", "id": @{Node.enabled}, "type": "bool", "access": "readWrite" },
  { "name": "Small", "id": @{Node.small}, "type": "uint8", "access": "readWrite" },
  { "name": "Medium", "id": @{Node.medium}, "type": "uint16", "access": "readWrite" },
  { "name": "Flags", "id": @{Node.flags}, "type": "uint32", "access": "readWrite" },
  { "name": "Wide", "id": @{Node.wide}, "type": "uint64", "access": "readWrite" },
  { "name": "SignedWide", "id": @{Node.signedWide}, "type": "int64", "access": "readWrite" },
  { "name": "Weight", "id": @{Node.weight}, "type": "float32", "access": "readWrite" },
  { "name": "Precision", "id": @{Node.precision}, "type": "float64", "access": "readWrite" },
  { "name": "Next", "id": @{Node.next}, "type": "Node?", "access": "readWrite" } ] },
{ "name": "IntegerWidthFields", "id": @{IntegerWidthFields}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Tiny", "id": @{IntegerWidthFields.tiny}, "type": "int8", "access": "readWrite" },
  { "name": "Narrow", "id": @{IntegerWidthFields.narrow}, "type": "int16", "access": "readWrite" } ] },
{ "name": "ScriptEnumTarget", "id": @{ScriptEnumTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Group", "id": @{ScriptEnumTarget.group}, "type": "TextureGroup", "access": "readWrite" },
  { "name": "Offset", "id": @{ScriptEnumTarget.bias}, "type": "Bias", "access": "readWrite" } ] },
{ "name": "IFixtureRanked", "id": @{IFixtureRanked}, "kind": "interface", "functions": [
  { "name": "Rank", "id": @{IFixtureRanked:Rank}, "returns": "int32", "pure": true } ] },
{ "name": "ScoreKeeper", "id": @{ScoreKeeper}, "kind": "object", "interfaces": [ "IFixtureRanked" ] },
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Remember", "id": @{CallTarget:Remember}, "parameters": [ { "name": "other", "type": "CallTarget?" } ] },
  { "name": "Total", "id": @{CallTarget:Total}, "returns": "int32", "pure": true } ] }
] })";

constexpr StringView Program = R"(class NodeProbe : Node {
    fn Store(e: bool, s: uint8, m: uint16, f: uint32, w: uint64, sw: int64, wt: float32, p: float64) {
        Enabled = e;
        Small = s;
        Medium = m;
        Flags = f;
        Wide = w;
        SignedWide = sw;
        Weight = wt;
        Precision = p;
    }

    fn Link(other: Node?) {
        Next = other;
    }
}

class WidthProbe : IntegerWidthFields {
    fn Store(a: int8, b: int16) {
        Tiny = a;
        Narrow = b;
    }
}

class EnumProbe : ScriptEnumTarget {
    fn Store(g: TextureGroup, b: Bias) {
        Group = g;
        Offset = b;
    }
}

class Keeper : CallTarget {
    fn Keep(other: CallTarget?) {
        Remember(other);
    }
}

fn ReadWide(n: Node): uint64 {
    return n.Wide;
}

fn ReadSigned(n: Node): int64 {
    return n.SignedWide;
}

fn ReadFlags(n: Node): uint32 {
    return n.Flags;
}

fn ReadWeight(n: Node): float32 {
    return n.Weight;
}

fn ReadTiny(w: IntegerWidthFields): int8 {
    return w.Tiny;
}

fn ReadNarrow(w: IntegerWidthFields): int16 {
    return w.Narrow;
}

fn ReadGroup(e: ScriptEnumTarget): TextureGroup {
    return e.Group;
}

fn Names(e: ScriptEnumTarget): string {
    return "${e.Group}/${e.Offset}";
}

fn RankOf(r: IFixtureRanked): int32 {
    return r.Rank();
}

fn IsRanked(n: Node): bool {
    if (let ranked = n as? IFixtureRanked) {
        return ranked.Rank() > 0;
    }

    return false;
}
)";

uint64 Signed(int64 value) noexcept {
    return static_cast<uint64>(value);
}

uint64 FloatBits(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

// 등록된 fixture 타입으로 schema를 만들고 Program을 컴파일·링크해 둔 묶음이다.
struct Scene {
    explicit Scene(Allocator& allocator, ObjectRegistry& registry) noexcept
        : schema(allocator), compiled(allocator),
          runtime(allocator, registry, registry.OwnerAccess()), detach{runtime.Session()} {
    }

    // 실패한 REQUIRE로 빠져나가도 runtime 소멸 전에 instance를 뗀다(종료 순서 — SR-D2).
    struct DetachAtExit {
        sparks::VmSession& session;

        ~DetachAtExit() {
            session.DetachAll();
        }
    };

    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ScriptRuntime runtime;
    DetachAtExit detach;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;

    bool Build(TypeRegistry& types) noexcept {
        const NamedTypeId named[] = {
            {"TextureGroup", GeneratedType<ScriptGrade>::Id()},
            {"Bias", GeneratedType<Bias>::Id()},
            {"IFixtureRanked", GeneratedType<IFixtureRanked>::Id()},
        };
        if (!ExpandSchema(types, named, SchemaText, schema)) {
            return false;
        }

        module = compiled.Build(schema.View(), Program);
        if (module == nullptr) {
            return false;
        }

        StringBuilder<256> reason(schema.GetAllocator());
        auto added = runtime.AddModule(*module, reason);
        linked = added ? added.Value() : nullptr;
        return linked != nullptr;
    }

    uint64 Vm(ObjectHandle handle) noexcept {
        return runtime.Host().ToVm(handle).Value();
    }

    // 최상위 함수 name을 객체 인자 하나로 부른다(결과는 ReturnedSlots).
    Result<sparks::VmCallResult> Read(StringView name, ObjectHandle object) noexcept {
        const uint64 refs[] = {Vm(object)};
        return runtime.Session().CallFunction(*linked, FunctionNamed(*module, name), {}, refs, {});
    }

    // className instance를 object에 붙이고 method를 부른다.
    bool Run(StringView className, ObjectHandle object, StringView method,
             Span<const uint64> scalars, Span<const uint64> refs) noexcept {
        uint32 instance = runtime.Session().Find(Vm(object));
        if (instance == sparks::NoBytecodeIndex) {
            sparks::VmCallResult init;
            auto created = runtime.Session().CreateInstance(Vm(object), *linked,
                                                            ClassNamed(*module, className), init);
            if (!created || created.Value() == sparks::NoBytecodeIndex) {
                return false;
            }

            instance = created.Value();
        }

        StringBuilder<64> qualified(schema.GetAllocator());
        qualified.Append(className).Append(".").Append(method);
        auto called = runtime.Session().Call(
            instance, *linked, FunctionNamed(*module, qualified.View()), scalars, refs, {});
        return called && called.Value().outcome == sparks::VmOutcome::Returned;
    }

    uint64 Returned() noexcept {
        return runtime.Session().Execution().ReturnedSlots()[0];
    }
};

bool Returned(const Result<sparks::VmCallResult>& called) noexcept {
    return called && called.Value().outcome == sparks::VmOutcome::Returned;
}

template <class T>
const T* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

} // namespace

// 정수·실수 경계, Hidden 열거자를 뺀 enum case 번호, interface 호출·`as?`.
TEST(ScriptHost_ConvertsValuesAtBoundaries) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5356, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto node = registry.NewObject<Node>(access, TypeIdOf<Node>(), {}, {});
            auto widths = registry.NewObject<IntegerWidthFields>(
                access, TypeIdOf<IntegerWidthFields>(), {}, {});
            auto enums =
                registry.NewObject<ScriptEnumTarget>(access, TypeIdOf<ScriptEnumTarget>(), {}, {});
            auto keeper = registry.NewObject<ScoreKeeper>(access, TypeIdOf<ScoreKeeper>(), {}, {});
            REQUIRE(node);
            REQUIRE(widths);
            REQUIRE(enums);
            REQUIRE(keeper);
            {
                Scene scene(allocator, registry);
                REQUIRE(scene.Build(types));
                CHECK(scene.compiled.FirstDiagnostic() == StringView());

                // 부호 없는 최댓값(0 확장 — int64 최댓값을 넘는 u64), int64 최솟값, Float32 반올림.
                const float weight = 0.1f;
                const uint64 stored[] = {1,
                                         NumericLimits<uint8>::Max(),
                                         NumericLimits<uint16>::Max(),
                                         NumericLimits<uint32>::Max(),
                                         NumericLimits<uint64>::Max(),
                                         Signed(NumericLimits<int64>::Min()),
                                         FloatBits(double(weight)),
                                         FloatBits(1e300)};
                REQUIRE(scene.Run("NodeProbe", node.Value().Handle(), "Store", stored, {}));
                const Node* fields = Read<Node>(registry, node.Value().Handle());
                REQUIRE(fields);
                CHECK(fields->enabled);
                CHECK(fields->small == NumericLimits<uint8>::Max());
                CHECK(fields->medium == NumericLimits<uint16>::Max());
                CHECK(fields->flags == NumericLimits<uint32>::Max());
                CHECK(fields->wide == NumericLimits<uint64>::Max());
                CHECK(fields->signedWide == NumericLimits<int64>::Min());
                CHECK(fields->weight == weight);
                CHECK(fields->precision == 1e300);
                REQUIRE(Returned(scene.Read("ReadWide", node.Value().Handle())));
                CHECK(scene.Returned() == NumericLimits<uint64>::Max());
                REQUIRE(Returned(scene.Read("ReadSigned", node.Value().Handle())));
                CHECK(scene.Returned() == Signed(NumericLimits<int64>::Min()));
                REQUIRE(Returned(scene.Read("ReadFlags", node.Value().Handle())));
                CHECK(scene.Returned() == NumericLimits<uint32>::Max());
                REQUIRE(Returned(scene.Read("ReadWeight", node.Value().Handle())));
                CHECK(scene.Returned() == FloatBits(double(weight)));

                // 부호 있는 좁은 정수의 최솟값(부호 확장 왕복).
                const uint64 narrow[] = {Signed(NumericLimits<int8>::Min()),
                                         Signed(NumericLimits<int16>::Min())};
                REQUIRE(scene.Run("WidthProbe", widths.Value().Handle(), "Store", narrow, {}));
                const IntegerWidthFields* width =
                    Read<IntegerWidthFields>(registry, widths.Value().Handle());
                REQUIRE(width);
                CHECK(width->tiny == NumericLimits<int8>::Min());
                CHECK(width->narrow == NumericLimits<int16>::Min());
                REQUIRE(Returned(scene.Read("ReadTiny", widths.Value().Handle())));
                CHECK(scene.Returned() == Signed(NumericLimits<int8>::Min()));
                REQUIRE(Returned(scene.Read("ReadNarrow", widths.Value().Handle())));
                CHECK(scene.Returned() == Signed(NumericLimits<int16>::Min()));

                // enum: case 1 = EightBitData(엔진 값 7), case 0 = Bias::Low(-2). 이름은 실효 도구
                // 이름.
                const uint64 cases[] = {1, 0};
                REQUIRE(scene.Run("EnumProbe", enums.Value().Handle(), "Store", cases, {}));
                const ScriptEnumTarget* chosen =
                    Read<ScriptEnumTarget>(registry, enums.Value().Handle());
                REQUIRE(chosen);
                CHECK(chosen->group == ScriptGrade::EightBitData);
                CHECK(chosen->bias == Bias::Low);
                REQUIRE(Returned(scene.Read("ReadGroup", enums.Value().Handle())));
                CHECK(scene.Returned() == 1);
                REQUIRE(Returned(scene.Read("Names", enums.Value().Handle())));
                Span<sparks::VmBuffer* const> text =
                    scene.runtime.Session().Execution().ReturnedBuffers();
                REQUIRE(text.Size() == 1);
                CHECK(sparks::VmStringOf(text[0]) == StringView("EightBitData/Low"));
                scene.runtime.Session().Execution().ReleaseReturned();

                // Hidden 열거자 값은 Sparks case가 없다 — 읽으면 계약 위반이다.
                {
                    auto lease = types.Acquire(TypeIdOf<ScriptEnumTarget>());
                    REQUIRE(lease);
                    PathStep step{};
                    for (const FieldSchema& field : lease.Value().Schema().fields) {
                        if (StringView(field.name.Data(), field.name.Size()) ==
                            StringView("group")) {
                            step.fieldId = field.id;
                        }
                    }

                    REQUIRE(step.fieldId != Guid{});
                    FieldValue hidden(allocator);
                    hidden.kind = ValueKind::Enum;
                    hidden.type = GeneratedType<ScriptGrade>::Id();
                    hidden.signedInteger = static_cast<int64>(ScriptGrade::Reserved13);
                    REQUIRE(PathWrite(registry, access, enums.Value().Handle(),
                                      PropertyPath{Span<const PathStep>(&step, 1)}, hidden));
                }
                auto faulted = scene.Read("ReadGroup", enums.Value().Handle());
                REQUIRE(faulted);
                CHECK(faulted.Value().outcome == sparks::VmOutcome::Faulted);
                CHECK(faulted.Value().fault.kind == sparks::VmFaultKind::ContractViolation);

                // interface 함수(주인 IFixtureRanked)와 interface `as?`(구현 표).
                REQUIRE(Returned(scene.Read("RankOf", keeper.Value().Handle())));
                CHECK(scene.Returned() == 1);
                REQUIRE(Returned(scene.Read("IsRanked", node.Value().Handle())));
                CHECK(scene.Returned() == 0);
            }
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 죽은 객체의 Ref는 인자·필드 값에서 null로 읽히고, 실패한 모듈 추가는 그 모듈의 묶음을 되돌린다.
TEST(ScriptHost_DeadReferencesReadAsNull) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5356, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            auto node = registry.NewObject<Node>(access, TypeIdOf<Node>(), {}, {});
            auto keeper = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            auto victim = registry.NewObject<Node>(access, TypeIdOf<Node>(), {}, {});
            auto target = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(node);
            REQUIRE(keeper);
            REQUIRE(victim);
            REQUIRE(target);
            {
                Scene scene(allocator, registry);
                REQUIRE(scene.Build(types));
                const uint64 deadNode = scene.Vm(victim.Value().Handle());
                const uint64 deadTarget = scene.Vm(target.Value().Handle());
                REQUIRE(registry.RequestDestroy(access, victim.Value().Handle()));
                REQUIRE(registry.RequestDestroy(access, target.Value().Handle()));
                victim.Value().Reset();
                target.Value().Reset();
                REQUIRE(registry.Collect(access));
                CHECK(!scene.runtime.Host().IsAlive(deadNode));

                // 죽은 Ref 필드 값은 null로 쓴다(fault 없음).
                const uint64 live[] = {scene.Vm(keeper.Value().Handle())};
                const uint64 deadNodes[] = {deadNode};
                REQUIRE(scene.Run("NodeProbe", node.Value().Handle(), "Link", {}, deadNodes));
                const Node* linked = Read<Node>(registry, node.Value().Handle());
                REQUIRE(linked);
                CHECK(linked->next.Handle().IsNull());

                // 죽은 Ref 인자는 null(Remember는 null이면 아무것도 하지 않는다), 산 Ref는 그대로.
                const uint64 deadTargets[] = {deadTarget};
                REQUIRE(scene.Run("Keeper", keeper.Value().Handle(), "Keep", {}, deadTargets));
                const CallTarget* kept = Read<CallTarget>(registry, keeper.Value().Handle());
                REQUIRE(kept);
                CHECK(kept->total == 0);
                REQUIRE(scene.Run("Keeper", keeper.Value().Handle(), "Keep", {}, live));
                CHECK(kept->total == 1000);

                // 실패한 모듈 추가는 앞서 묶은 수로 되돌린다(TruncateBindings).
                const usize before = scene.runtime.Host().BindingCount();
                StringBuilder<SchemaBytes> wrong(allocator);
                const NamedTypeId named[] = {
                    {"TextureGroup", GeneratedType<ScriptGrade>::Id()},
                    {"Bias", GeneratedType<Bias>::Id()},
                    {"IFixtureRanked", GeneratedType<IFixtureRanked>::Id()},
                };
                REQUIRE(ExpandSchema(types, named, SchemaText, wrong));
                // Wide를 int64로 선언한 schema(엔진은 uint64) — 서술자 불일치로 링크가 거부된다.
                StringBuilder<SchemaBytes> mismatched(allocator);
                const StringView wide = R"("type": "uint64")";
                const usize at = wrong.View().Find(wide, StringComparison::CaseSensitive);
                REQUIRE(at != StringView::NotFound);
                mismatched.Append(StringView(wrong.View().Data(), at))
                    .Append(R"("type": "int64")")
                    .Append(StringView(wrong.View().Data() + at + wide.ByteCount(),
                                       wrong.View().ByteCount() - at - wide.ByteCount()));
                Compiled other(allocator);
                const sparks::BytecodeModule* bad =
                    other.Build(mismatched.View(),
                                "fn W(n: Node): int64 {\n    return n.Wide;\n}\n\nfn Count(t: "
                                "CallTarget): int32 {\n    return t.Total();\n}\n",
                                "Other.spark");
                CHECK(other.FirstDiagnostic() == StringView());
                REQUIRE(bad);
                StringBuilder<256> reason(allocator);
                CHECK(!scene.runtime.AddModule(*bad, reason));
                CHECK(scene.runtime.Host().BindingCount() == before);
            }
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_host_value_tests_file
