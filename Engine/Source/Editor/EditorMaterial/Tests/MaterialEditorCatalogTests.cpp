#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorCatalog.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <TestSupport/Test.h>

// 머티리얼 편집기 catalog 시험이다(Docs/Design/Terrain 14.6.1절 "에디터 catalog"): 노드 등록이 바뀐
// 뒤 창이 없으면 새 노드가 보이고 옛 세션을 닫는다. 창이 열려 있으면 옛 catalog를 쓰고 Warning을
// 등록 번호마다 한 번 남긴다. 세션을 닫지 못하면 옛것을 쓴다. 쉬는 동안 등록이 바뀌면 lease를
// 놓는다.
namespace material_editor_catalog_tests_file {

using namespace rocks;
using editor::MaterialEditorCatalog;
using editor::MaterialEditorCatalogUsers;

namespace {

constexpr StringView FirstNodeType = "Test.EditorCatalogA";
constexpr StringView SecondNodeType = "Test.EditorCatalogB";

constexpr material::MaterialPinDefinition CatalogPins[] = {
    material::MaterialInput("A", material::MaterialPinType::Numeric, "A",
                            material::MaterialPinDefault::Scalar(0.0f)),
    material::MaterialOutput("Result", material::MaterialPinType::Numeric, "Result"),
};

constexpr material::MaterialNodeDefinition CatalogNode(StringView type) noexcept {
    return material::MaterialNode(type)
        .Pins(CatalogPins)
        .Menu("Catalog", "Test", "", "A test node.");
}

constexpr material::MaterialNodeDefinition FirstNodes[] = {CatalogNode(FirstNodeType)};
constexpr material::MaterialNodeDefinition SecondNodes[] = {CatalogNode(SecondNodeType)};
constexpr Span<const material::MaterialNodeDefinition> FirstLists[] = {FirstNodes};
constexpr Span<const material::MaterialNodeDefinition> SecondLists[] = {SecondNodes};

// 편집기 카테고리의 Warning과 Error를 센다.
class CatalogLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("EditorMaterial")) {
            warnings += event.level == LogLevel::Warning ? 1u : 0u;
            errors += event.level == LogLevel::Error ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

struct CatalogBench {
    CatalogBench() noexcept
        : logs(allocator, LogConfig()), names(allocator), library(allocator),
          catalog(allocator,
                  MaterialEditorCatalogUsers{
                      .context = this, .anyWindow = &AnyWindow, .closeSessions = &CloseSessions},
                  library) {
    }

    static LogSystemConfig LogConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    static bool AnyWindow(void* context) noexcept {
        return static_cast<CatalogBench*>(context)->windowOpen;
    }

    static Result<usize> CloseSessions(void* context,
                                       const nodegraph::NodeTypeRegistry& registry) noexcept {
        auto& self = *static_cast<CatalogBench*>(context);
        ++self.closes;
        self.closed = &registry;
        return self.closeError == ErrorCode::None ? Result<usize>::Success(1)
                                                  : Result<usize>::Failure(self.closeError);
    }

    bool Ready() noexcept {
        return names.Initialize().IsOk() && logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    Result<material::MaterialNodeRegistration>
    Register(StringView name, Span<const Span<const material::MaterialNodeDefinition>> lists,
             ModuleLease lease = {}) noexcept {
        return library.Register(material::MaterialNodeGroup{name, lists, {}, nullptr, Move(lease)});
    }

    // 사본 수를 leases에 세는 lease다.
    ModuleLease CountedLease() noexcept {
        auto lease = ModuleLease::Acquire(
            this, [](void* context) noexcept { ++static_cast<CatalogBench*>(context)->leases; },
            [](void* context) noexcept { --static_cast<CatalogBench*>(context)->leases; });
        return lease ? Move(lease.Value()) : ModuleLease();
    }

    // 지금 catalog가 그 종류를 아는가다.
    bool Knows(StringView type) noexcept {
        auto name = names.TryIntern(type);
        return name && catalog.Get() != nullptr &&
               catalog.Get()->Catalog().Find(name.Value()) != nullptr;
    }

    SystemAllocator allocator;
    CatalogLogSink sink;
    LogSystem logs;
    bool windowOpen = false;
    ErrorCode closeError = ErrorCode::None;
    uint32 closes = 0;
    const nodegraph::NodeTypeRegistry* closed = nullptr;
    int32 leases = 0;
    NamePool names;
    material::MaterialNodeLibrary library;
    MaterialEditorCatalog catalog;
};

} // namespace

// pool이 없으면 만들지 않는다. 등록이 그대로면 같은 catalog를 쓰고 세션을 건드리지 않는다.
TEST(MaterialEditorCatalog_BuildsOnce) {
    CatalogBench bench;
    REQUIRE(bench.Ready());
    CHECK(bench.catalog.Get() == nullptr);
    CHECK(bench.catalog.Ensure(nullptr).Error() == ErrorCode::NotReady);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    const MaterialCookCatalog* first = bench.catalog.Get();
    REQUIRE(first != nullptr);
    CHECK(static_cast<bool>(bench.catalog.Visuals()));
    CHECK(bench.Knows("Material.Add"));
    CHECK(!bench.Knows(FirstNodeType));
    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.catalog.Get() == first);
    CHECK(bench.closes == 0);

    bench.catalog.Release();
    CHECK(bench.catalog.Get() == nullptr);
    CHECK(!bench.catalog.Visuals());
    CHECK(bench.closes == 1);
    bench.catalog.Release();
    CHECK(bench.closes == 1);
}

// 창이 없을 때 등록이 바뀌면 바로 놓는다: 옛 등록부의 세션을 닫고, 다음 Ensure가 새 노드로 만든다.
// 해제하면 lease가 모두 돌아온다(모듈이 내려갈 수 있다).
TEST(MaterialEditorCatalog_IdleChangeReleasesAndRebuilds) {
    CatalogBench bench;
    REQUIRE(bench.Ready());
    REQUIRE(bench.catalog.Ensure(&bench.names));
    const nodegraph::NodeTypeRegistry* old = &bench.catalog.Get()->Registry();
    auto registered = bench.Register("First", FirstLists, bench.CountedLease());
    REQUIRE(registered);
    CHECK(bench.catalog.Get() == nullptr);
    CHECK(bench.closes == 1);
    CHECK(bench.closed == old);

    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.Knows(FirstNodeType));
    CHECK(bench.leases > 1);
    registered.Value().Reset();
    CHECK(bench.catalog.Get() == nullptr);
    CHECK(bench.leases == 0);
}

// 창이 열려 있으면 옛 catalog가 그대로이고 Warning은 등록 번호마다 한 번이다. 창을 닫은 뒤의
// Ensure가 세션을 닫고 바꾼다.
TEST(MaterialEditorCatalog_OpenWindowKeepsOld) {
    CatalogBench bench;
    REQUIRE(bench.Ready());
    LogInstallScope installed(bench.logs);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    const MaterialCookCatalog* old = bench.catalog.Get();
    bench.windowOpen = true;
    auto first = bench.Register("First", FirstLists);
    REQUIRE(first);
    CHECK(bench.catalog.Get() == old);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.catalog.Get() == old);
    CHECK(!bench.Knows(FirstNodeType));
    CHECK(bench.closes == 0);
    bench.logs.Pump();
    CHECK(bench.sink.warnings == 1);

    auto second = bench.Register("Second", SecondLists);
    REQUIRE(second);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    bench.logs.Pump();
    CHECK(bench.sink.warnings == 2);

    bench.windowOpen = false;
    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.closes == 1);
    CHECK(bench.Knows(FirstNodeType));
    CHECK(bench.Knows(SecondNodeType));
    bench.logs.Pump();
    CHECK(bench.sink.warnings == 2);
    CHECK(bench.sink.errors == 0);
}

// 세션을 닫지 못하면(열린 transaction) Error를 남기고 옛 catalog를 계속 쓴다. 닫을 수 있게 되면
// 다음 Ensure가 바꾼다.
TEST(MaterialEditorCatalog_CloseFailureKeepsOld) {
    CatalogBench bench;
    REQUIRE(bench.Ready());
    LogInstallScope installed(bench.logs);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    const MaterialCookCatalog* old = bench.catalog.Get();
    const editor::GraphVisualRegistry* visuals = bench.catalog.Visuals().Get();
    bench.closeError = ErrorCode::Busy;
    auto registered = bench.Register("First", FirstLists);
    REQUIRE(registered);
    CHECK(bench.catalog.Get() == old);
    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.catalog.Get() == old);
    CHECK(bench.catalog.Visuals().Get() == visuals);
    CHECK(bench.closes == 2);
    bench.logs.Pump();
    CHECK(bench.sink.errors == 2);

    bench.closeError = ErrorCode::None;
    REQUIRE(bench.catalog.Ensure(&bench.names));
    CHECK(bench.Knows(FirstNodeType));
    bench.logs.Pump();
    CHECK(bench.sink.errors == 2);
}

} // namespace material_editor_catalog_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
