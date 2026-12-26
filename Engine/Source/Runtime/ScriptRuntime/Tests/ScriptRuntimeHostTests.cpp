#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2b(Docs/Design/ScriptRuntime/README.ko.md SR-D2·4절)의 시험이다: VM Ref 값과
// handle의 왕복(slot·generation, null 0, 다른 Registry WrongContext), 생존 판정(파괴 요청·0), 문맥
// handle, 시험에서 컴파일한 Sparks 모듈을 runtime에 더해 실행하고 runtime을 Registry보다 먼저
// 닫는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
namespace script_runtime_host_tests_file {

namespace {

struct Thing final : Object {};

constexpr TypeId ThingType{0x5352485354, 1};

bool RegisterThing(TypeRegistry& types) noexcept {
    return types.Register(TypeSchema{ThingType, 1, {}, {"Thing", 5}}, MakeRuntimeTypeOps<Thing>())
        .IsOk();
}

} // namespace

namespace {

void CountFrameEnd(void* context, ScriptRuntime&) noexcept {
    ++*static_cast<uint32*>(context);
}

} // namespace

// RemoveListener는 context가 같은 것만 모두 빼고, 없는 context에는 아무 일도 하지 않는다.
TEST(ScriptRuntime_RemovesListenersByContext) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterThing(types));
    {
        ObjectRegistry registry(allocator, types, {0x5352, 9});
        ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
        uint32 kept = 0;
        uint32 removed = 0;
        REQUIRE(runtime.AddListener({&removed, &CountFrameEnd}));
        REQUIRE(runtime.AddListener({&kept, &CountFrameEnd}));
        REQUIRE(runtime.AddListener({&removed, &CountFrameEnd}));
        runtime.NotifyFrameEnd();
        CHECK(kept == 1 && removed == 2);
        runtime.RemoveListener(&removed);
        runtime.RemoveListener(&types);
        runtime.NotifyFrameEnd();
        CHECK(kept == 2 && removed == 2);
    }
    CHECK(types.Shutdown());
}

// 파괴 대기·묶음 시험의 조회 상태다(query context).
struct Deferral {
    ObjectHandle pending[4] = {};
    ObjectHandle bundles[4][2] = {}; // (객체, 묶음)
    uint32 bundleQueries = 0;

    static bool IsPending(void* context, ObjectHandle object) noexcept {
        for (const ObjectHandle candidate : static_cast<Deferral*>(context)->pending) {
            if (!candidate.IsNull() && candidate == object) {
                return true;
            }
        }

        return false;
    }

    static ObjectHandle BundleOf(void* context, ObjectHandle object) noexcept {
        Deferral& self = *static_cast<Deferral*>(context);
        ++self.bundleQueries;
        for (const auto& entry : self.bundles) {
            if (entry[0] == object) {
                return entry[1];
            }
        }

        return ObjectHandle{};
    }
};

// 스크립트 관찰 판정(ScriptRuntime 12장 15절 b2-D7): 파괴 대기는 Registry로는 살아 있지만(IsAlive)
// 관찰은 null이고, 파괴 대기인 viewer와 같은 묶음만 보인다. 살아 있는 viewer에는 예외가
// 없다(리뷰 M1). 묶음이 null이면 자기 자신만 같다. 묶음 조회는 대상이 파괴 대기일 때만 한다.
TEST(ScriptHost_VisibilityOfPendingDestroy) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterThing(types));
    {
        ObjectRegistry registry(allocator, types, {0x5352, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        auto actor = registry.NewObject<Thing>(access, ThingType);
        auto part = registry.NewObject<Thing>(access, ThingType);
        auto other = registry.NewObject<Thing>(access, ThingType);
        auto loose = registry.NewObject<Thing>(access, ThingType);
        REQUIRE(actor && part && other && loose);
        const ObjectHandle a = actor.Value().Handle();
        const ObjectHandle c = part.Value().Handle();
        const ObjectHandle o = other.Value().Handle();
        const ObjectHandle l = loose.Value().Handle();
        const uint64 va = host.ToVm(a).Value();
        const uint64 vc = host.ToVm(c).Value();
        const uint64 vo = host.ToVm(o).Value();
        const uint64 vl = host.ToVm(l).Value();

        // 조회가 없으면 파괴 대기가 없다.
        CHECK(host.IsVisible(vc, 0) && !host.IsPendingDestroy(vc));

        Deferral deferral;
        deferral.bundles[0][0] = a;
        deferral.bundles[0][1] = a;
        deferral.bundles[1][0] = c;
        deferral.bundles[1][1] = a;
        deferral.bundles[2][0] = o;
        deferral.bundles[2][1] = o;
        host.SetPendingDestroyQuery(&Deferral::IsPending, &deferral);
        host.SetLifetimeBundleQuery(&Deferral::BundleOf, &deferral);

        // 파괴 대기가 없으면 보이고 묶음을 묻지 않는다.
        CHECK(host.IsVisible(vc, va));
        CHECK(deferral.bundleQueries == 0);

        // Component c만 파괴 대기: 살아 있는 소유 Actor viewer에도 null이다.
        deferral.pending[0] = c;
        CHECK(host.IsAlive(vc) && host.IsPendingDestroy(vc));
        CHECK(!host.IsVisible(vc, 0));
        CHECK(!host.IsVisible(vc, va));
        CHECK(host.IsVisible(vc, vc)); // 정리 hook의 self
        CHECK(host.IsVisible(va, vc)); // 살아 있는 소유 Actor는 보통 규칙

        // 소유 Actor도 파괴 대기: 같은 묶음끼리 보이고 다른 묶음은 null이다.
        deferral.pending[1] = a;
        deferral.pending[2] = o;
        CHECK(host.IsVisible(vc, va) && host.IsVisible(va, vc));
        CHECK(!host.IsVisible(vo, va) && !host.IsVisible(va, vo));

        // 묶음이 null인 객체(World 밖)는 자기 자신만 같은 묶음이다(null끼리 같지 않다).
        deferral.pending[3] = l;
        CHECK(host.IsVisible(vl, vl));
        CHECK(!host.IsVisible(vl, va));
        CHECK(!host.IsVisible(va, vl));

        // 묶음 조회가 없으면 자기 자신만 같다.
        host.SetLifetimeBundleQuery(nullptr, nullptr);
        CHECK(!host.IsVisible(vc, va) && host.IsVisible(vc, vc));

        // Registry 파괴는 viewer와 무관하게 죽음이다.
        REQUIRE(registry.RequestDestroy(access, c));
        CHECK(!host.IsAlive(vc) && !host.IsVisible(vc, vc));
        host.SetPendingDestroyQuery(nullptr, nullptr);
    }
}

// VM Ref 값 ↔ handle 왕복과 생존 판정, 다른 Registry의 handle 거부, 문맥 handle.
TEST(ScriptHost_HandleRoundTripAndLiveness) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterThing(types));
    {
        ObjectRegistry registry(allocator, types, {0x5352, 1});
        ObjectRegistry other(allocator, types, {0x5352, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        {
            auto thing = registry.NewObject<Thing>(access, ThingType);
            auto stranger = other.NewObject<Thing>(other.OwnerAccess(), ThingType);
            REQUIRE(thing);
            REQUIRE(stranger);
            const ObjectHandle handle = thing.Value().Handle();
            auto encoded = host.ToVm(handle);
            REQUIRE(encoded);
            CHECK(encoded.Value() != 0);
            CHECK(host.FromVm(encoded.Value()) == handle);
            CHECK(host.IsAlive(encoded.Value()));
            CHECK(host.ToVm(ObjectHandle{}).Value() == 0);
            CHECK(host.FromVm(0).IsNull());
            CHECK(!host.IsAlive(0));
            CHECK(host.ToVm(stranger.Value().Handle()).Error() == ErrorCode::WrongContext);
            CHECK(host.SetContext(ScriptContextKind::World, stranger.Value().Handle()).Error() ==
                  ErrorCode::WrongContext);
            CHECK(host.SetContext(ScriptContextKind::Count, handle).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(host.Context(ScriptContextKind::World).IsNull());
            REQUIRE(host.SetContext(ScriptContextKind::World, handle));
            CHECK(host.Context(ScriptContextKind::World) == handle);

            // World 파괴 지연(Registry로는 Alive)은 살아 있고, Registry 파괴 요청은 죽었다(FD8 —
            // Registry 접근도 Destroyed).
            host.SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; }, nullptr);
            CHECK(host.IsAlive(encoded.Value()));
            host.SetPendingDestroyQuery(nullptr, nullptr);
            REQUIRE(registry.RequestDestroy(access, handle));
            CHECK(!host.IsAlive(encoded.Value()));
            thing.Value().Reset();
            REQUIRE(registry.Collect(access));
            CHECK(!host.IsAlive(encoded.Value()));

            // 회수한 slot을 새 객체가 다시 써도 옛 Ref 값(generation 다름)은 죽었다.
            auto reused = registry.NewObject<Thing>(access, ThingType);
            REQUIRE(reused);
            CHECK(!host.IsAlive(encoded.Value()));
            CHECK(host.IsAlive(host.ToVm(reused.Value().Handle()).Value()));

            // slot(ClusterSlotLimit 미만)·generation 최댓값도 왕복하고 host 값 공간(bit 63 —
            // 20장 24.5절 c2-D1)에 닿지 않는다.
            const ObjectHandle extreme{registry.HandleDomain(),
                                       RegistryOptions::ClusterSlotLimit - 1,
                                       NumericLimits<uint32>::Max()};
            auto packed = host.ToVm(extreme);
            REQUIRE(packed);
            CHECK(!IsScriptHostValue(packed.Value()));
            CHECK(host.FromVm(packed.Value()) == extreme);

            // ID 없는 엔진 참조는 사유와 함께 거부한다(이름으로 대신 묶지 않는다 — EI2c2).
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            request.name = "Thing.Ping";
            StringBuilder<256> reason(allocator);
            CHECK(host.Bind(request, reason).Error() == ErrorCode::InvalidArgument);
            CHECK(reason.View().Find("Thing.Ping", StringComparison::CaseSensitive) !=
                  StringView::NotFound);
        }

        REQUIRE(other.Shutdown(other.OwnerAccess()));
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(types.Shutdown());
}

// 시험에서 컴파일한 모듈을 runtime에 더해 실행하고, runtime을 Registry보다 먼저 닫는다.
TEST(ScriptRuntime_RunsModuleBeforeRegistryCloses) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        ObjectRegistry registry(allocator, types, {0x5352, 3});
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build({}, R"(fn Answer(): int {
    return 40 + 2;
}
)");
        REQUIRE(module);
        {
            ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(linked);
            const uint32 answer = FunctionNamed(*module, "Answer");
            REQUIRE(answer != sparks::NoBytecodeIndex);
            auto called = runtime.Session().CallFunction(*linked.Value(), answer, {}, {}, {});
            REQUIRE(called);
            CHECK(called.Value().outcome == sparks::VmOutcome::Returned);

            // 같은 경로의 모듈을 다시 더하면 거부하고 아무것도 더하지 않는다.
            StringBuilder<256> again(allocator);
            CHECK(!runtime.AddModule(*module, again));
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    }

    REQUIRE(types.Shutdown());
}

} // namespace script_runtime_host_tests_file
