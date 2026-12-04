#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f4(Docs/Design/ScriptRuntime.ko.md 12절 — 수학 미러)의 시험이다: 엔진 수학 미러
// 14종 필드(MathTarget — MathFixture.h)를 Sparks 수학 값으로 쓰고 읽어 VM slot과 엔진 성분 순서를
// 직접 대조하고, float 반올림·경계, 유한성 거부, 같은 값 쓰기와 통지 수, setter·getter·ReadOnly
// 필드, 수학 매개변수·반환·Result<Transform>, 파괴 지연 0 값, 묶기 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_math_tests_file {

namespace {

constexpr usize SchemaBytes = 8192;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "MathTarget", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Flat", "id": @{MathTarget.flat}, "type": "vec2", "access": "readWrite" },
  { "name": "FlatPrecise", "id": @{MathTarget.flatPrecise}, "type": "vec2", "access": "readWrite" },
  { "name": "Offset", "id": @{MathTarget.offset}, "type": "vec3", "access": "readWrite" },
  { "name": "OffsetPrecise", "id": @{MathTarget.offsetPrecise}, "type": "vec3", "access": "readWrite" },
  { "name": "Weights", "id": @{MathTarget.weights}, "type": "vec4", "access": "readWrite" },
  { "name": "WeightsPrecise", "id": @{MathTarget.weightsPrecise}, "type": "vec4", "access": "readWrite" },
  { "name": "Turn", "id": @{MathTarget.turn}, "type": "quat", "access": "readWrite" },
  { "name": "TurnPrecise", "id": @{MathTarget.turnPrecise}, "type": "quat", "access": "readWrite" },
  { "name": "Heading", "id": @{MathTarget.heading}, "type": "Rotator", "access": "readWrite" },
  { "name": "HeadingPrecise", "id": @{MathTarget.headingPrecise}, "type": "Rotator", "access": "readWrite" },
  { "name": "Tint", "id": @{MathTarget.tint}, "type": "Color", "access": "readWrite" },
  { "name": "Placement", "id": @{MathTarget.placement}, "type": "Transform", "access": "readWrite" },
  { "name": "Pose", "id": @{MathTarget.pose}, "type": "Transform", "access": "readWrite" },
  { "name": "PosePrecise", "id": @{MathTarget.posePrecise}, "type": "Transform", "access": "readWrite" },
  { "name": "Aimed", "id": @{MathTarget.aimed}, "type": "vec3", "access": "readWrite" },
  { "name": "Viewed", "id": @{MathTarget.viewed}, "type": "vec3", "access": "readWrite" },
  { "name": "Fixed", "id": @{MathTarget.fixed}, "type": "vec3", "access": "readWrite" },
  { "name": "Ratio", "id": @{MathTarget.ratio}, "type": "float32", "access": "readWrite" } ], "functions": [
  { "name": "Shift", "id": @{MathTarget:Shift}, "parameters": [ { "name": "value", "type": "vec3" } ], "returns": "vec3" },
  { "name": "Compose", "id": @{MathTarget:Compose}, "parameters": [ { "name": "rotation", "type": "quat" }, { "name": "fail", "type": "bool" } ], "returns": "Result<Transform>" },
  { "name": "Narrow", "id": @{MathTarget:Narrow}, "parameters": [ { "name": "value", "type": "Rotator" } ], "returns": "Rotator" },
  { "name": "Broken", "id": @{MathTarget:Broken}, "returns": "vec3" } ] }
] })";

constexpr StringView Program = R"(class Probe : MathTarget {
    fn GFlat(): vec2 { return Flat; }
    fn SFlat(v: vec2) { Flat = v; }
    fn GFlatPrecise(): vec2 { return FlatPrecise; }
    fn SFlatPrecise(v: vec2) { FlatPrecise = v; }
    fn GOffset(): vec3 { return Offset; }
    fn SOffset(v: vec3) { Offset = v; }
    fn GOffsetPrecise(): vec3 { return OffsetPrecise; }
    fn SOffsetPrecise(v: vec3) { OffsetPrecise = v; }
    fn GWeights(): vec4 { return Weights; }
    fn SWeights(v: vec4) { Weights = v; }
    fn GWeightsPrecise(): vec4 { return WeightsPrecise; }
    fn SWeightsPrecise(v: vec4) { WeightsPrecise = v; }
    fn GTurn(): quat { return Turn; }
    fn STurn(v: quat) { Turn = v; }
    fn GTurnPrecise(): quat { return TurnPrecise; }
    fn STurnPrecise(v: quat) { TurnPrecise = v; }
    fn GHeading(): Rotator { return Heading; }
    fn SHeading(v: Rotator) { Heading = v; }
    fn GHeadingPrecise(): Rotator { return HeadingPrecise; }
    fn SHeadingPrecise(v: Rotator) { HeadingPrecise = v; }
    fn GTint(): Color { return Tint; }
    fn STint(v: Color) { Tint = v; }
    fn GPlacement(): Transform { return Placement; }
    fn SPlacement(v: Transform) { Placement = v; }
    fn GPose(): Transform { return Pose; }
    fn SPose(v: Transform) { Pose = v; }
    fn GPosePrecise(): Transform { return PosePrecise; }
    fn SPosePrecise(v: Transform) { PosePrecise = v; }
    fn GAimed(): vec3 { return Aimed; }
    fn SAimed(v: vec3) { Aimed = v; }
    fn GViewed(): vec3 { return Viewed; }
    fn SViewed(v: vec3) { Viewed = v; }
    fn SFixed(v: vec3) { Fixed = v; }
    fn GRatio(): float32 { return Ratio; }
    fn SRatio(v: float32) { Ratio = v; }

    fn CallShift(v: vec3): vec3 {
        return Shift(v);
    }

    fn CallCompose(q: quat): Transform {
        let r = Compose(q, false);
        if (let t = r.Value) {
            return t;
        }

        return Placement;
    }

    fn ComposeFails(q: quat): bool {
        let r = Compose(q, true);
        if (let e = r.Error) {
            return e == Error.NotFound;
        }

        return false;
    }

    fn CallNarrow(v: Rotator): Rotator {
        return Narrow(v);
    }

    fn CallBroken(): vec3 {
        return Broken();
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000000701", "aliases": [], "retired": false }
] })json";

constexpr TypeId ProbeType{0, 0x701};

// 수학 값의 최대 VM slot 수다(Transform).
constexpr usize MaxSlots = 10;

// float 최댓값(FLT_MAX)과 그 반 ulp(2^103) 안의 더 큰 double이다.
constexpr double FloatMax = 3.4028234663852886e38;
constexpr double FloatMaxNear = 3.4028234663852886e38 + 1.2676506002282294e30;

// double 양의 무한의 비트다.
constexpr uint64 InfinityBits = 0x7FF0000000000000ull;

uint64 Bits(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

double Real(uint64 slot) noexcept {
    return platform::BitCast<double>(slot);
}

const MathTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<MathTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

// MathTarget의 C++ 필드 name의 FieldId다(없으면 0).
Guid FieldId(ObjectRegistry& registry, StringView name) noexcept {
    auto lease = registry.Types().Acquire(TypeIdOf<MathTarget>());
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

sparks::BytecodeStableId StableIdOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

// 미러 하나의 시험 행이다(VM slot 수, 성분이 float인지, Probe 메서드 이름 뒤 글자).
struct MirrorCase {
    const char* name;
    usize slots;
    bool narrow;
};

constexpr MirrorCase Cases[] = {{"Flat", 2, true},    {"FlatPrecise", 2, false},
                                {"Offset", 3, true},  {"OffsetPrecise", 3, false},
                                {"Weights", 4, true}, {"WeightsPrecise", 4, false},
                                {"Turn", 4, true},    {"TurnPrecise", 4, false},
                                {"Heading", 3, true}, {"HeadingPrecise", 3, false},
                                {"Tint", 4, true},    {"Placement", 10, false},
                                {"Pose", 10, true},   {"PosePrecise", 10, false}};

// 시험 성분 값이다(slot마다 다르고 float로 정확하다 — 성분 순서를 본다).
double Component(usize index) noexcept {
    return 1.5 + static_cast<double>(index) * (index % 2 == 0 ? 1.0 : -1.25);
}

} // namespace

// 미러 14종 왕복·성분 순서, float 반올림·경계, 같은 값·통지 수, setter·getter·ReadOnly, 함수
// 인자·반환·Result, 유한성 거부, 파괴 지연 0 값, 묶기 거부.
TEST(ScriptMath_MapsMirrorValues) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x534D, 4});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            // instance는 세 번째 fault에서 격리되므로(SparksRuntime 2.6절) fault 시험은 새
            // 객체에서.
            const auto fresh = [&](ObjectHandle& handle) noexcept {
                auto made = registry.NewObject<MathTarget>(access, ProbeType, {}, {});
                if (!made) {
                    return sparks::NoBytecodeIndex;
                }

                handle = made.Value().Handle();
                return runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            };
            const auto callOn = [&](uint32 target, StringView method, Span<const uint64> scalars,
                                    sparks::VmOutcome expected =
                                        sparks::VmOutcome::Returned) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Probe.").Append(method);
                auto called = runtime.Session().Call(target, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == expected;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            ObjectHandle handle{};
            const uint32 instance = fresh(handle);
            REQUIRE(instance != sparks::NoBytecodeIndex);

            // 미러마다 쓰기 → 읽기 왕복(VM slot 직접 대조).
            for (const MirrorCase& entry : Cases) {
                uint64 slots[MaxSlots] = {};
                for (usize index = 0; index < entry.slots; ++index) {
                    slots[index] = Bits(Component(index));
                }

                StringBuilder<64> setter(allocator);
                setter.Append("S").Append(entry.name);
                StringBuilder<64> getter(allocator);
                getter.Append("G").Append(entry.name);
                if (!callOn(instance, setter.View(), Span<const uint64>(slots, entry.slots))) {
                    FailWith("write", setter.View());
                }

                REQUIRE(callOn(instance, getter.View(), {}));
                REQUIRE(runtime.Session().Execution().ReturnedSlots().Size() == entry.slots);
                for (usize index = 0; index < entry.slots; ++index) {
                    if (Real(returned(index)) != Component(index)) {
                        FailWith("read back", getter.View());
                    }
                }
            }

            // 엔진 성분 순서(VM → 엔진): 이름으로 대응시킨 멤버마다 본다.
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->flat.x == 1.5f && fields->flat.y == 0.25f);
                CHECK(fields->offsetPrecise.x == 1.5 && fields->offsetPrecise.y == 0.25 &&
                      fields->offsetPrecise.z == Component(2));
                CHECK(fields->weights.w == Component(3));
                CHECK(fields->turn.x == 1.5f && fields->turn.w == static_cast<float>(Component(3)));
                CHECK(fields->heading.pitch == 1.5f && fields->heading.yaw == 0.25f &&
                      fields->heading.roll == static_cast<float>(Component(2)));
                CHECK(fields->tint.r == 1.5f && fields->tint.a == static_cast<float>(Component(3)));
                // Transform: VM은 Location 3·Rotation 4·Scale 3, 엔진 멤버 선언은 rotation 먼저.
                CHECK(fields->placement.translation.x == Component(0));
                CHECK(fields->placement.translation.z == Component(2));
                CHECK(fields->placement.rotation.x == Component(3));
                CHECK(fields->placement.rotation.w == Component(6));
                CHECK(fields->placement.scale.x == Component(7));
                CHECK(fields->placement.scale.z == Component(9));
                CHECK(fields->pose.rotation.y == static_cast<float>(Component(4)));
                CHECK(fields->posePrecise.scale.y == Component(8));
            }

            // float 반올림: 0.1은 가장 가까운 float로 들어가고 그 값으로 읽힌다.
            const uint64 tenth[] = {Bits(0.1), Bits(0.0), Bits(0.0)};
            REQUIRE(callOn(instance, "SOffset", tenth));
            REQUIRE(callOn(instance, "GOffset", {}));
            CHECK(Real(returned(0)) == static_cast<double>(0.1f));
            // FLT_MAX 반 ulp 안은 FLT_MAX로 반올림된다.
            const uint64 near[] = {Bits(FloatMaxNear), Bits(0.0), Bits(0.0)};
            REQUIRE(callOn(instance, "SOffset", near));
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(static_cast<double>(fields->offset.x) == FloatMax);
            }

            // 같은 값 쓰기는 통지하지 않고, 바뀐 쓰기는 잎 수와 무관하게 한 번 알린다(−0은 +0과
            // 다르다).
            const Guid offsetId = FieldId(registry, "offset");
            int32 offsetChanges = 0;
            auto subscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{offsetId},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++offsetChanges; }));
            REQUIRE(subscribed);
            const uint64 zero[] = {Bits(0.0), Bits(0.0), Bits(0.0)};
            REQUIRE(callOn(instance, "SOffset", zero));
            CHECK(offsetChanges == 1);
            REQUIRE(callOn(instance, "SOffset", zero));
            CHECK(offsetChanges == 1);
            const uint64 negative[] = {Bits(-0.0), Bits(0.0), Bits(0.0)};
            REQUIRE(callOn(instance, "SOffset", negative));
            CHECK(offsetChanges == 2);

            // setter 필드: setter 한 번(Apply 한 번)·통지 한 번, 같은 값은 setter 규칙대로 아무것도
            // 하지 않는다.
            const Guid aimedId = FieldId(registry, "aimed");
            int32 aimedChanges = 0;
            auto aimedSubscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{aimedId},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++aimedChanges; }));
            REQUIRE(aimedSubscribed);
            const uint64 aim[] = {Bits(1.0), Bits(2.0), Bits(3.0)};
            REQUIRE(callOn(instance, "SAimed", aim));
            REQUIRE(callOn(instance, "SAimed", aim));
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->aimed.x == 1.0f && fields->aimed.y == 2.0f &&
                      fields->aimed.z == 3.0f);
                CHECK(fields->aimedApplies == 1);
            }

            CHECK(aimedChanges == 1);

            // getter 필드: 쓰기는 메모리에 모든 잎을 그대로 두고, 읽기는 getter 값(x + 1)이다.
            const uint64 view[] = {Bits(1.0), Bits(2.0), Bits(3.0)};
            REQUIRE(callOn(instance, "SViewed", view));
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->viewed.x == 1.0f && fields->viewed.y == 2.0f &&
                      fields->viewed.z == 3.0f);
            }

            REQUIRE(callOn(instance, "GViewed", {}));
            CHECK(Real(returned(0)) == 2.0);
            CHECK(Real(returned(1)) == 2.0);
            // getter 필드는 같은 값 판정이 없어 같은 값 쓰기도 쓰고 알린다(CN-D25 — 메모리를 getter
            // 밖에서 비교할 수단이 없다).
            int32 viewedChanges = 0;
            auto viewedSubscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{FieldId(registry, "viewed")},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++viewedChanges; }));
            REQUIRE(viewedSubscribed);
            REQUIRE(callOn(instance, "SViewed", view));
            CHECK(viewedChanges == 1);

            // 수학 매개변수·반환(값 순서 — 비대칭 값).
            const uint64 shift[] = {Bits(1.5), Bits(2.5), Bits(-3.5)};
            REQUIRE(callOn(instance, "CallShift", shift));
            CHECK(Real(returned(0)) == 2.5);
            CHECK(Real(returned(1)) == 4.5);
            CHECK(Real(returned(2)) == -0.5);
            const uint64 rotation[] = {Bits(0.5), Bits(-0.5), Bits(0.25), Bits(0.75)};
            REQUIRE(callOn(instance, "CallCompose", rotation));
            REQUIRE(runtime.Session().Execution().ReturnedSlots().Size() == 10);
            const double composed[] = {1.0, 2.0, 3.0, 0.5, -0.5, 0.25, 0.75, 2.0, 2.0, 2.0};
            for (usize index = 0; index < 10; ++index) {
                CHECK(Real(returned(index)) == composed[index]);
            }

            REQUIRE(callOn(instance, "ComposeFails", rotation));
            CHECK(returned(0) == 1);
            const uint64 turn[] = {Bits(10.5), Bits(20.25), Bits(-30.125)};
            REQUIRE(callOn(instance, "CallNarrow", turn));
            CHECK(Real(returned(0)) == 10.5);
            CHECK(Real(returned(1)) == 20.25);
            CHECK(Real(returned(2)) == -30.125);

            // 파괴 지연 대상의 수학 반환 함수는 부르지 않고 모든 성분 0을 돌려준다.
            int32 calls = 0;
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                calls = fields->calls;
            }

            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(callOn(instance, "CallShift", shift));
            CHECK(returned(0) == 0 && returned(1) == 0 && returned(2) == 0);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            {
                const MathTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->calls == calls);
            }

            // 계약 위반(새 객체마다 — 원인 로그): float 범위 밖 수학 성분·float32 단일 값, ReadOnly
            // 미러 필드, 엔진 NaN 반환·필드.
            {
                ObjectHandle other{};
                const uint32 target = fresh(other);
                REQUIRE(target != sparks::NoBytecodeIndex);
                const uint64 huge[] = {Bits(3.5e38), Bits(0.0), Bits(0.0)};
                CHECK(callOn(target, "SOffset", huge, sparks::VmOutcome::Faulted));
                const uint64 hugeRatio[] = {Bits(3.5e38)};
                CHECK(callOn(target, "SRatio", hugeRatio, sparks::VmOutcome::Faulted));
                const MathTarget* fields = Read(registry, other);
                REQUIRE(fields);
                CHECK(fields->offset.x == 0.0f);
                CHECK(fields->ratio == 0.0f);
            }

            {
                ObjectHandle other{};
                const uint32 target = fresh(other);
                REQUIRE(target != sparks::NoBytecodeIndex);
                CHECK(callOn(target, "SFixed", aim, sparks::VmOutcome::Faulted));
                CHECK(callOn(target, "CallBroken", {}, sparks::VmOutcome::Faulted));
            }

            {
                ObjectHandle other{};
                const uint32 target = fresh(other);
                REQUIRE(target != sparks::NoBytecodeIndex);
                FieldValue nan(allocator);
                nan.kind = ValueKind::Float32;
                nan.float32 = platform::BitCast<float>(reflection_fixture::QuietNaNBits);
                const PathStep step{FieldId(registry, "ratio")};
                REQUIRE(PathWrite(registry, access, other,
                                  PropertyPath{Span<const PathStep>(&step, 1)}, nan));
                CHECK(callOn(target, "GRatio", {}, sparks::VmOutcome::Faulted));
                // 미러 필드의 NaN 성분(잎 경로 쓰기)도 읽기가 계약 위반이다.
                auto offsetLease =
                    registry.Types().AcquireValueType(TypeIdOf<Vec3>(), TypeKind::Struct);
                REQUIRE(offsetLease);
                Guid yId{};
                for (const FieldSchema& member : offsetLease.Value().Schema().fields) {
                    if (StringView(member.name.Data(), member.name.Size()) == StringView("y")) {
                        yId = member.id;
                    }
                }

                const PathStep leaf[] = {PathStep{FieldId(registry, "offset")}, PathStep{yId}};
                REQUIRE(PathWrite(registry, access, other,
                                  PropertyPath{Span<const PathStep>(leaf, 2)}, nan));
                CHECK(callOn(target, "GOffset", {}, sparks::VmOutcome::Faulted));
            }

            {
                // 무한 성분(double 미러)도 같다.
                ObjectHandle other{};
                const uint32 target = fresh(other);
                REQUIRE(target != sparks::NoBytecodeIndex);
                auto preciseLease =
                    registry.Types().AcquireValueType(TypeIdOf<Vec3d>(), TypeKind::Struct);
                REQUIRE(preciseLease);
                Guid zId{};
                for (const FieldSchema& member : preciseLease.Value().Schema().fields) {
                    if (StringView(member.name.Data(), member.name.Size()) == StringView("z")) {
                        zId = member.id;
                    }
                }

                FieldValue infinite(allocator);
                infinite.kind = ValueKind::Float64;
                infinite.float64 = platform::BitCast<double>(InfinityBits);
                const PathStep leaf[] = {PathStep{FieldId(registry, "offsetPrecise")},
                                         PathStep{zId}};
                REQUIRE(PathWrite(registry, access, other,
                                  PropertyPath{Span<const PathStep>(leaf, 2)}, infinite));
                CHECK(callOn(target, "GOffsetPrecise", {}, sparks::VmOutcome::Faulted));
            }

            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("does not fit the engine float32 component"));
            CHECK(CapturedScriptLogs.Contains("Engine math value component 1 is not finite"));
            CHECK(CapturedScriptLogs.Contains("Engine math value component 2 is not finite"));
            CHECK(CapturedScriptLogs.Contains(
                "member 'MathTarget.Offset' failed to convert the field value"));
            CHECK(CapturedScriptLogs.Contains("does not fit an engine float32"));
            CHECK(CapturedScriptLogs.Contains("Engine math value component 0 is not finite"));
            CHECK(CapturedScriptLogs.Contains("is not finite; scripts only receive"));
            CHECK(
                CapturedScriptLogs.Contains("member 'MathTarget.Fixed' failed to write the field"));

            // 묶기: 미러 Optional은 대응이 없고(f5e), 서술자가 다르면 거부한다. 표 밖
            // 미러(IntVec3)는 엔진 struct로 묶인다(EI2f5c — 노출 금지는 메타 컴파일러 SparksBinding
            // B4가 막는다).
            ScriptHost host(allocator, registry, access);
            StringBuilder<256> why(allocator);
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.owner = StableIdOf(TypeIdOf<MathTarget>());
            const char* const unmapped[] = {"maybe"};
            for (const char* name : unmapped) {
                why.Clear();
                request.name = name;
                request.descriptor = ">st";
                request.id = StableIdOf(FieldId(registry, name));
                CHECK(host.Bind(request, why).Error() == ErrorCode::Unsupported);
            }

            why.Clear();
            request.name = "MathTarget.Offset";
            request.descriptor = ">v2";
            request.id = StableIdOf(FieldId(registry, "offset"));
            CHECK(host.Bind(request, why).Error() == ErrorCode::InvalidArgument);
            CHECK(why.View().Find("'>v3'", StringComparison::CaseSensitive) !=
                  StringView::NotFound);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_math_tests_file
