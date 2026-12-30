#include <AssetRuntime/Package.h>
#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f3(Docs/Design/ScriptRuntime/README.ko.md 12절 — Soft)의 시험이다: 엔진
// SoftObjectReference 필드·함수 인자·반환(ScriptSoftTarget — ScriptSoftAssets.h)을 Sparks
// `Soft<T>?`(Scalar [있음, AssetLo, AssetHi])로 읽고 쓰고, 객체 경로가 있는 값의 읽기 거부, VM이
// 만들 수 없는 값의 쓰기 거부, 파괴 지연 대상의 0 값(null) 반환을 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using asset_fixture::ScriptSoftTarget;
namespace script_soft_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Pack", "id": "5a7e0000000000000000000000000f01", "kind": "asset" },
{ "name": "ScriptSoftTarget", "id": @{ScriptSoftTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Asset", "id": @{ScriptSoftTarget.asset}, "type": "Soft<Pack>?", "access": "readWrite" } ], "functions": [
  { "name": "Same", "id": @{ScriptSoftTarget:Same}, "returns": "Soft<Pack>?" },
  { "name": "Exact", "id": @{ScriptSoftTarget:Exact}, "returns": "Soft<Pack>?" },
  { "name": "Holds", "id": @{ScriptSoftTarget:Holds}, "parameters": [ { "name": "value", "type": "Soft<Pack>?" } ], "returns": "bool" } ] }
] })";

constexpr StringView Program = R"(fn AssetOf(t: ScriptSoftTarget?): Soft<Pack>? {
    if (let x = t) {
        return x.Asset;
    }

    return null;
}

class Probe : ScriptSoftTarget {
    fn Store(v: Soft<Pack>?) {
        Asset = v;
    }

    fn CopyFrom(other: ScriptSoftTarget?) {
        if (let o = other) {
            Asset = o.Asset;
        }
    }

    fn Clear() {
        Asset = null;
    }

    fn HasAsset(): bool {
        return Asset != null;
    }

    fn SameValue(): Soft<Pack>? {
        return Same();
    }

    fn ExactIsSet(): bool {
        return Exact() != null;
    }

    fn SameIsSet(): bool {
        return Same() != null;
    }

    fn HoldsGiven(v: Soft<Pack>?): bool {
        return Holds(v);
    }

    fn HoldsSame(): bool {
        return Holds(Same());
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000000601", "aliases": [], "retired": false }
] })json";

constexpr TypeId ProbeType{0, 0x601};

// 시험 에셋 id다(high·low가 다르다 — slot 순서를 본다).
constexpr Guid PackId{0x1111222233334444ull, 0x5555666677778888ull};

// SoftTarget의 C++ 필드 이름 name의 FieldId다(없으면 0).
Guid MemberId(ObjectRegistry& registry, StringView name) noexcept {
    auto lease = registry.Types().Acquire(TypeIdOf<ScriptSoftTarget>());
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

// ScriptSoftTarget::Lookup의 FunctionId다(없으면 0).
Guid LookupId(ObjectRegistry& registry) noexcept {
    auto function = registry.Types().FindFunctionByName(TypeIdOf<ScriptSoftTarget>(), "Lookup");
    return function ? function.Value().Schema().id : Guid{};
}

sparks::BytecodeStableId StableIdOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

// object의 asset 필드에 (id, path)를 경로 쓰기로 둔다.
bool WriteAsset(Allocator& allocator, ObjectRegistry& registry, ObjectHandle object, Guid id,
                StringView path) noexcept {
    const Guid field = MemberId(registry, "asset");
    FieldValue value(allocator);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = id;
    if (!value.string.TryAssign(path)) {
        return false;
    }

    const PathStep step{field};
    return static_cast<bool>(PathWrite(registry, registry.OwnerAccess(), object,
                                       PropertyPath{Span<const PathStep>(&step, 1)}, value));
}

const ScriptSoftTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<ScriptSoftTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

} // namespace

// Soft 필드·인자·반환의 왕복, 경로 있는 값 거부, 만들 수 없는 VM 값 거부, 파괴 지연의 null 반환.
TEST(ScriptSoft_MapsAssetReferences) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterAssetRuntimeTypes(registration));
    REQUIRE(generated::AssetTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5353, 3});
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
            auto probe = registry.NewObject<ScriptSoftTarget>(access, ProbeType, {}, {});
            auto other =
                registry.NewObject<ScriptSoftTarget>(access, TypeIdOf<ScriptSoftTarget>(), {}, {});
            REQUIRE(probe);
            REQUIRE(other);
            const ObjectHandle probeHandle = probe.Value().Handle();
            const ObjectHandle otherHandle = other.Value().Handle();
            const uint64 probeVm = runtime.Host().ToVm(probeHandle).Value();
            const uint64 otherVm = runtime.Host().ToVm(otherHandle).Value();
            const uint32 instance = runtime.Session().Find(probeVm);
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto callOn = [&](uint32 target, StringView method, Span<const uint64> scalars,
                                    Span<const uint64> refs,
                                    sparks::VmOutcome expected =
                                        sparks::VmOutcome::Returned) noexcept {
                auto called = runtime.Session().Call(
                    target, *linked.Value(), FunctionNamed(*module, method), scalars, refs, {});
                return called && called.Value().outcome == expected;
            };
            const auto call =
                [&](StringView method, Span<const uint64> scalars, Span<const uint64> refs,
                    sparks::VmOutcome expected = sparks::VmOutcome::Returned) noexcept {
                    return callOn(instance, method, scalars, refs, expected);
                };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            const auto assetOf = [&](uint64 object) noexcept {
                const uint64 refs[] = {object};
                auto called = runtime.Session().CallFunction(
                    *linked.Value(), FunctionNamed(*module, "AssetOf"), {}, refs, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };

            // null 필드는 [0, 0, 0]이다.
            REQUIRE(assetOf(otherVm));
            CHECK(runtime.Session().Execution().ReturnedSlots().Size() == 3);
            CHECK(returned(0) == 0);
            REQUIRE(call("Probe.HasAsset", {}, {}));
            CHECK(returned(0) == 0);

            // 에셋 필드는 [1, low, high]다.
            REQUIRE(WriteAsset(allocator, registry, otherHandle, PackId, StringView()));
            REQUIRE(assetOf(otherVm));
            CHECK(returned(0) == 1);
            CHECK(returned(1) == PackId.low);
            CHECK(returned(2) == PackId.high);

            // 다른 객체의 값을 복사해 쓴다(엔진 → VM → 엔진 왕복).
            const uint64 otherRefs[] = {otherVm};
            REQUIRE(call("Probe.CopyFrom", {}, otherRefs));
            {
                const ScriptSoftTarget* fields = Read(registry, probeHandle);
                REQUIRE(fields);
                CHECK(fields->asset.asset.value == PackId);
                CHECK(fields->asset.objectPath.ByteCount() == 0);
            }

            REQUIRE(call("Probe.HasAsset", {}, {}));
            CHECK(returned(0) == 1);

            // 함수 반환·인자(VM이 준 slot의 순서 — [있음, low, high]).
            REQUIRE(call("Probe.SameIsSet", {}, {}));
            CHECK(returned(0) == 1);
            REQUIRE(call("Probe.HoldsSame", {}, {}));
            CHECK(returned(0) == 1);
            const uint64 given[] = {1, PackId.low, PackId.high};
            REQUIRE(call("Probe.HoldsGiven", given, {}));
            CHECK(returned(0) == 1);
            const uint64 swapped[] = {1, PackId.high, PackId.low};
            REQUIRE(call("Probe.HoldsGiven", swapped, {}));
            CHECK(returned(0) == 0);

            // VM slot에서 쓰기, null 쓰기.
            const Guid stored{0xAAAAull, 0xBBBBull};
            const uint64 written[] = {1, stored.low, stored.high};
            REQUIRE(call("Probe.Store", written, {}));
            {
                const ScriptSoftTarget* fields = Read(registry, probeHandle);
                REQUIRE(fields);
                CHECK(fields->asset.asset.value == stored);
            }

            REQUIRE(call("Probe.Clear", {}, {}));
            {
                const ScriptSoftTarget* fields = Read(registry, probeHandle);
                REQUIRE(fields);
                CHECK(fields->asset.IsNull());
            }

            // VM이 만들 수 없는 값(에셋 없는 있음, 0·1 밖 있음, 0이 아닌 slot을 단 없음)은 필드
            // 쓰기·함수 인자 모두 계약 위반이고 필드는 그대로다. instance는 세 번째 fault에서
            // 격리되므로(SparksRuntime 2.6절) 값마다 새 Probe 객체에서 본다.
            const uint64 empty[] = {1, 0, 0};
            const uint64 strange[] = {2, PackId.low, PackId.high};
            const uint64 dirty[] = {0, 7, 9};
            const Span<const uint64> invalid[] = {empty, strange, dirty};
            const auto freshProbe = [&](ObjectHandle& handle) noexcept {
                auto made = registry.NewObject<ScriptSoftTarget>(access, ProbeType, {}, {});
                if (!made) {
                    return sparks::NoBytecodeIndex;
                }

                handle = made.Value().Handle();
                return runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            };
            for (const Span<const uint64>& value : invalid) {
                ObjectHandle handle{};
                const uint32 target = freshProbe(handle);
                REQUIRE(target != sparks::NoBytecodeIndex);
                REQUIRE(callOn(target, "Probe.Store", written, {}));
                CHECK(callOn(target, "Probe.Store", value, {}, sparks::VmOutcome::Faulted));
                CHECK(callOn(target, "Probe.HoldsGiven", value, {}, sparks::VmOutcome::Faulted));
                const ScriptSoftTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->asset.asset.value == stored);
            }

            // 원인(slot 값)과 멤버 이름이 로그에 남는다(조용한 Fault 없음).
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("Script Soft value [1, 0, 0]"));
            CHECK(CapturedScriptLogs.Contains("Script Soft value [2, "));
            CHECK(CapturedScriptLogs.Contains("Script Soft value [0, 7, 9]"));
            CHECK(CapturedScriptLogs.Contains(
                "member 'ScriptSoftTarget.Asset' failed to convert a script"));
            CHECK(CapturedScriptLogs.Contains(
                "member 'ScriptSoftTarget.Holds' failed to convert a script"));

            // 객체 경로가 있는 값은 Sparks Soft로 나타낼 수 없어 읽기가 계약 위반이다. 스크립트가
            // 쓰면 에셋만 남는다(경로는 비워진다).
            {
                ObjectHandle handle{};
                const uint32 target = freshProbe(handle);
                REQUIRE(target != sparks::NoBytecodeIndex);
                REQUIRE(WriteAsset(allocator, registry, handle, PackId, "Body.Socket"));
                CHECK(callOn(target, "Probe.HasAsset", {}, {}, sparks::VmOutcome::Faulted));
                CHECK(!assetOf(runtime.Host().ToVm(handle).Value()));
                // 엔진 함수가 경로 있는 값을 돌려줘도 같다.
                CHECK(callOn(target, "Probe.ExactIsSet", {}, {}, sparks::VmOutcome::Faulted));
                logs.Pump();
                CHECK(CapturedScriptLogs.Contains("object path ('Body.Socket')"));
                CHECK(CapturedScriptLogs.Contains(
                    "member 'ScriptSoftTarget.Asset' failed to convert the field"));
                CHECK(CapturedScriptLogs.Contains(
                    "member 'ScriptSoftTarget.Exact' failed to convert the result"));
                REQUIRE(callOn(target, "Probe.Store", written, {}));
                const ScriptSoftTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->asset.asset.value == stored);
                CHECK(fields->asset.objectPath.ByteCount() == 0);
            }

            REQUIRE(call("Probe.Store", written, {}));

            // 함수 반환 slot은 [1, low, high]다.
            REQUIRE(call("Probe.SameValue", {}, {}));
            CHECK(returned(0) == 1);
            CHECK(returned(1) == stored.low);
            CHECK(returned(2) == stored.high);

            // 파괴 지연 대상의 Soft 반환 함수는 부르지 않고 0 값(null — 세 slot 모두 0)을 돌려준다.
            int32 calls = 0;
            {
                const ScriptSoftTarget* fields = Read(registry, probeHandle);
                REQUIRE(fields);
                calls = fields->calls;
            }

            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(call("Probe.SameValue", {}, {}));
            CHECK(returned(0) == 0);
            CHECK(returned(1) == 0);
            CHECK(returned(2) == 0);
            REQUIRE(call("Probe.SameIsSet", {}, {}));
            CHECK(returned(0) == 0);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            {
                const ScriptSoftTarget* fields = Read(registry, probeHandle);
                REQUIRE(fields);
                CHECK(fields->calls == calls);
            }

            // 묶기: 서술자가 엔진 필드와 다르면, Result의 성공 값이 Soft면 거부한다.
            ScriptHost host(allocator, registry, access);
            StringBuilder<256> why(allocator);
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.name = "ScriptSoftTarget.Asset";
            request.descriptor = ">?<zs3>";
            request.owner = StableIdOf(TypeIdOf<ScriptSoftTarget>());
            request.id = StableIdOf(MemberId(registry, "asset"));
            CHECK(host.Bind(request, why).Error() == ErrorCode::InvalidArgument);
            CHECK(why.View().Find("'>?<zs2>'", StringComparison::CaseSensitive) !=
                  StringView::NotFound);
            why.Clear();
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            request.name = "ScriptSoftTarget.Lookup";
            request.descriptor = "x>R<?<zs2>>";
            request.id = StableIdOf(LookupId(registry));
            CHECK(host.Bind(request, why).Error() == ErrorCode::Unsupported);
            CHECK(why.View().Find("Result of an object or Soft reference",
                                  StringComparison::CaseSensitive) != StringView::NotFound);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_soft_tests_file
