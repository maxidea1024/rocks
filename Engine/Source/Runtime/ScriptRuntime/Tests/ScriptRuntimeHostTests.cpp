#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <TestSupport/Test.h>

// ScriptRuntime EI2b(Docs/Design/ScriptRuntime.ko.md SR-D2·4절)의 시험이다: VM Ref 값과 handle의
// 왕복(slot·generation, null 0, 다른 Registry WrongContext), 생존 판정(파괴 요청·0), 문맥 handle,
// 시험에서 컴파일한 Sparks 모듈을 runtime에 더해 실행하고 runtime을 Registry보다 먼저 닫는다.
using namespace rocks;
namespace script_runtime_host_tests_file {

namespace {

struct Thing final : Object {};

constexpr TypeId ThingType{0x5352485354, 1};

bool RegisterThing(TypeRegistry& types) noexcept {
    return types.Register(TypeSchema{ThingType, 1, {}, {"Thing", 5}}, MakeRuntimeTypeOps<Thing>())
        .IsOk();
}

// 시험 안에서 Sparks 소스 하나를 컴파일한다(SparksCompiler는 시험만 쓴다 — SR-D1).
class Compiled {
public:
    explicit Compiled(Allocator& allocator) noexcept
        : sources_(allocator), diagnostics_(allocator), compilation_(allocator, sources_) {
    }

    const sparks::BytecodeModule* Build(StringView program) noexcept {
        auto package =
            sources_.TryAdd("Game/SparksPackage.json5",
                            R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics_);
        auto main = sources_.TryAdd("Game/Main.spark", program, diagnostics_);
        if (!package || !main) {
            return nullptr;
        }

        auto added = compilation_.AddPackage(package.Value());
        if (!added || !compilation_.AddModule(added.Value(), main.Value(), "Main.spark") ||
            !compilation_.Check(diagnostics_) || diagnostics_.Count() != 0) {
            return nullptr;
        }

        return compilation_.ModuleBytecode(0);
    }

private:
    sparks::SourceSet sources_;
    sparks::DiagnosticList diagnostics_;
    sparks::Compilation compilation_;
};

uint32 FunctionNamed(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.functions.Size(); ++index) {
        if (module.String(module.functions[index].name) == name) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

} // namespace

// VM Ref 값 ↔ handle 왕복과 생존 판정, 다른 Registry의 handle 거부, 문맥 handle.
TEST(ScriptHost_HandleRoundTripAndLiveness) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterThing(types));
    {
        ObjectRegistry registry(allocator, types, {0x5352, 1});
        ObjectRegistry other(allocator, types, {0x5352, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(registry, access);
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
            CHECK(host.SetContext(stranger.Value().Handle()).Error() == ErrorCode::WrongContext);
            REQUIRE(host.SetContext(handle));

            // 파괴 요청 대상은 같은 프레임에 아직 살아 있다(B12 — const 읽기만 된다).
            REQUIRE(registry.RequestDestroy(access, handle));
            CHECK(host.IsAlive(encoded.Value()));
            thing.Value().Reset();
            REQUIRE(registry.Collect(access));
            CHECK(!host.IsAlive(encoded.Value()));

            // 회수한 slot을 새 객체가 다시 써도 옛 Ref 값(generation 다름)은 죽었다.
            auto reused = registry.NewObject<Thing>(access, ThingType);
            REQUIRE(reused);
            CHECK(!host.IsAlive(encoded.Value()));
            CHECK(host.IsAlive(host.ToVm(reused.Value().Handle()).Value()));

            // slot·generation 최댓값도 왕복한다.
            const ObjectHandle extreme{registry.HandleDomain(), NumericLimits<uint32>::Max(),
                                       NumericLimits<uint32>::Max()};
            auto packed = host.ToVm(extreme);
            REQUIRE(packed);
            CHECK(host.FromVm(packed.Value()) == extreme);

            // 엔진 묶기는 EI2c2 전까지 사유와 함께 거부한다(조용히 0을 묶지 않는다).
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            request.name = "Thing.Ping";
            StringBuilder<256> reason(allocator);
            CHECK(host.Bind(request, reason).Error() == ErrorCode::Unsupported);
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
        const sparks::BytecodeModule* module = compiled.Build(R"(fn Answer(): int {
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
