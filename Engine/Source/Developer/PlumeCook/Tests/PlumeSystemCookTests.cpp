#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/PlumeNoStoreCompileCache.h"
#include "../Private/PlumeNuggetCompileCache.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Plume/PlumeCompiledFormat.h>
#include <PlumeCompiler/PlumeCachedCompile.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeCompiler/PlumeResolvedScript.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
#include <PlumeCompiler/PlumeSystemAssetRequest.h>
#include <PlumeCompiler/PlumeSystemCompileInputs.h>
#include <PlumeCook/PlumeSystemCookVersions.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

// PU5h3b2 시스템 쿠킹 처리기 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2): 쿠킹 패키지의 compiled가 직접 컴파일과
// byte로 같고 에디터 값이 되돌아오며, 호출 대상은 의존 열기로 찾고(못 찾거나 버전이 없으면
// PlumeSystemCompileFailed와 해석기 Warning), Warning은 처리기 경고, 타입 다름·이미터 버전 없음
// 진단, 너겟 적중·대조, 설정 키, 등록, Build 의존 hook.
namespace rocks::plume_system_cook_test {

namespace {

constexpr StringView SystemCookResolveWarning =
    "Plume cook of {Asset} could not resolve script {Script} version {Version}: {Reason} "
    "({Error})";
// hook 시험의 호출 대상 아래 값이다.
constexpr uint64 SystemCookCallLowA = 7;
constexpr uint64 SystemCookCallLowB = 5;
constexpr uint64 SystemCookCallLowC = 9;
constexpr uint64 SystemCookCallLowD = 11;
// 너겟 시험 원소 byte다.
constexpr uint8 SystemCookFormatByte = 0x11;
constexpr uint8 SystemCookOtherByte = 0x22;
constexpr uint8 SystemCookKeySeed = 0x5A;
// 쿠킹 전 에디터 compiled byte다(되돌림 확인 — 빈 ref가 아닌 실제 값).
constexpr uint8 SystemCookEditorBytes[] = {0x31, 0x32, 0x33};
// 직접 해석기가 돌려주는 판이다(해석기 판 계약 — 빈 판이 아니어야 한다, 09.8.6절).
constexpr Guid SystemCookDirectVersion{0x504c554d45435644ull, 1};

// 쓰기를 늘 거절하는 출력이다(쓰기 실패 뒤 되돌림).
class SystemCookFailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override {
        (void)offset;
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

// 모듈 스크립트 버전 그래프를 돌려주는 해석기다(직접 컴파일 비교).
class SystemCookDirectResolver final : public PlumeScriptResolver {
public:
    explicit SystemCookDirectResolver(const nodegraph::GraphDocument& graph) noexcept
        : graph_(&graph) {
    }

    Result<PlumeResolvedScript> ResolveScript(AssetId script,
                                              Guid version) const noexcept override {
        (void)version;
        if (!(script == SystemCookId(SystemCookScriptLow))) {
            return Result<PlumeResolvedScript>::Failure(ErrorCode::NotFound);
        }

        return Result<PlumeResolvedScript>::Success(
            PlumeResolvedScript{graph_, Span<const PlumeCompileVariable>(), SystemCookDirectVersion,
                                false, StringView(), StringView()});
    }

private:
    const nodegraph::GraphDocument* graph_;
};

// 같은 자산을 쿠킹 선택으로 직접 컴파일한 형식 byte다.
Array<uint8> SystemCookDirect(SystemCookScene& scene) noexcept {
    PlumeSystemCompileInputs inputs(scene.env.registry);
    Need(static_cast<bool>(
             BuildPlumeSystemCompileRequest(scene.Objects(), scene.system, true, inputs)),
         "direct request was not built");
    SystemCookDirectResolver resolver(scene.At<PlumeScriptVersion>(scene.scriptVersion).graph);
    inputs.scripts = &resolver;
    PlumeNoStoreCompileCache none;
    auto compiled = CompilePlumeSystemCached(inputs.Request(), none);
    Need(compiled && compiled.Value().succeeded, "direct compile failed");
    return Move(compiled.Value().format);
}

bool SystemCookSame(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 쿠킹한 에디터 시스템의 compiled다(되돌림 확인).
BulkDataRef SystemCookEditorCompiled(SystemCookScene& scene) noexcept {
    return scene.At<PlumeSystem>(scene.system).compiled;
}

// 에디터 시스템의 compiled를 실제 bulk 값으로 두고 그 ref를 돌려준다(빈 ref면 교환을 확인할 수
// 없다).
BulkDataRef SystemCookSetEditorCompiled(SystemCookScene& scene) noexcept {
    auto added = scene.bulk.AddCopy(Span<const uint8>(SystemCookEditorBytes));
    Need(static_cast<bool>(added), "editor compiled was not added");
    scene.At<PlumeSystem>(scene.system).compiled = added.Value();
    return added.Value();
}

bool SystemCookSameRef(const BulkDataRef& left, const BulkDataRef& right) noexcept {
    return left.bulkId == right.bulkId && left.rawBytes == right.rawBytes &&
           left.hash == right.hash;
}

bool SystemCookHasWarning(const SystemCookOut& out, AssetDiagnosticCode code,
                          uint32 setting) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == code && warning.setting == setting) {
            return true;
        }
    }

    return false;
}

// 디스크 너겟 캐시다(임시 프로젝트).
struct SystemCookNuggets {
    explicit SystemCookNuggets(Allocator& allocator) noexcept
        : project("plume_system_cook_nuggets"), settings(allocator),
          cache(allocator, platform::PhysicalFileSystem(), clock) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) &&
                static_cast<bool>(cache.Open(settings, project.Root()));
    }

    uint64 Hits() const noexcept {
        const NuggetCacheStats stats = cache.Stats();
        return stats.memoryHits + stats.localHits;
    }

    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    NuggetCache cache;
    bool ready = false;
};

PlumeCompileCacheEntry SystemCookEntry(uint8 value) noexcept {
    PlumeCompileCacheEntry entry;
    Need(entry.format.TryPushBack(value).IsOk() && entry.messages.TryPushBack(value).IsOk(),
         "entry failed");
    return entry;
}

ContentHash SystemCookKey(uint8 seed) noexcept {
    ContentHash key;
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        key.bytes[index] = static_cast<uint8>(seed + index);
    }

    return key;
}

ContentHash SystemCookSettingsKey(const PlumeSystemCookVersions& versions) noexcept {
    NuggetKeyWriter writer;
    WritePlumeSystemCookSettings(writer, versions);
    auto key = writer.Finish();
    Need(static_cast<bool>(key), "settings key failed");
    return key.Value();
}

} // namespace

// 쿠킹 패키지의 compiled는 같은 자산을 쿠킹 선택으로 직접 컴파일한 형식과 byte로 같고, 쿠킹
// 시스템에는 EditorOnly 그래프가 없으며, 에디터 시스템의 compiled는 되돌아온다. 호출 대상은 의존
// 열기로 한 번 연다.
TEST(PlumeSystemCook_WritesCompiledFormat) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    const BulkDataRef before = SystemCookSetEditorCompiled(scene);
    const Array<uint8> direct = SystemCookDirect(scene);
    REQUIRE(!direct.IsEmpty());

    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(out.warnings.IsEmpty());
    CHECK(opener.opened == 1);
    CHECK(SystemCookSameRef(SystemCookEditorCompiled(scene), before));

    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const Array<uint8> compiled = scene.LoadedCompiled(loaded);
    CHECK(SystemCookSame(compiled.View(), direct.View()));
    auto cookedSystem = scene.cooked->Resolve<PlumeSystem>(scene.cooked->OwnerAccess(), loaded);
    REQUIRE(cookedSystem && cookedSystem.Value().Get());
    CHECK(cookedSystem.Value().Get().Value()->graph.graphs.IsEmpty());
    PlumeCompiledSystemData data;
    CHECK(ReadPlumeCompiledSystemData(compiled.View(), data));
}

// 열 수 없는 호출 대상 → ScriptNotFound → PlumeSystemCompileFailed(detail = 그 code), 해석기
// Warning, 쿠킹 패키지 없음, 에디터 값 되돌림 그대로.
TEST(PlumeSystemCook_MissingCallTargetFails) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    const BulkDataRef before = SystemCookSetEditorCompiled(scene);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    auto cooked = scene.Cook(out, &opener);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(out.failure.code == AssetDiagnosticCode::PlumeSystemCompileFailed);
    CHECK(out.failure.detail == static_cast<uint64>(PlumeCompileMessageCode::ScriptNotFound));
    CHECK(out.failure.asset == SystemCookId(SystemCookSystemLow));
    CHECK(out.sink.Bytes().IsEmpty());
    CHECK(logs.Count(LogLevel::Warning, SystemCookResolveWarning) >= 1);
    CHECK(SystemCookSameRef(SystemCookEditorCompiled(scene), before));
}

// 고른 버전이 없는 호출 → 같은 실패와 해석기 Warning.
TEST(PlumeSystemCook_MissingCallVersionFails) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callVersion = SystemCookVersion(SystemCookMissingVersionLow);
    scene.Build(shape);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut out(scene.env.allocator);
    auto cooked = scene.Cook(out, &opener);
    REQUIRE(!cooked);
    CHECK(out.failure.code == AssetDiagnosticCode::PlumeSystemCompileFailed);
    CHECK(out.failure.detail == static_cast<uint64>(PlumeCompileMessageCode::ScriptNotFound));
    CHECK(logs.Count(LogLevel::Warning, SystemCookResolveWarning) >= 1);
}

// 컴파일 Warning(시스템 상태를 쓰지 않음)은 처리기 경고(setting = code)이고 쿠킹은 성공한다.
TEST(PlumeSystemCook_CompileWarningIsCookWarning) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.writeSystemState = false;
    shape.callScript = false;
    scene.Build(shape);
    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(
        SystemCookHasWarning(out, AssetDiagnosticCode::PlumeSystemCompileWarning,
                             static_cast<uint32>(PlumeCompileMessageCode::SystemStateNotWritten)));
    CHECK(!out.sink.Bytes().IsEmpty());
}

// 대표 에셋이 시스템이 아니면 TypeMismatch, 의존 열기가 없으면 InvalidArgument다.
TEST(PlumeSystemCook_RejectsWrongInputs) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    SystemCookOpener opener;
    SystemCookOut wrong(scene.env.allocator);
    auto typed = scene.Cook(wrong, &opener, nullptr, false, scene.scriptPackage.Handle(),
                            SystemCookId(SystemCookScriptLow));
    REQUIRE(!typed);
    CHECK(typed.Error() == ErrorCode::TypeMismatch);
    CHECK(wrong.failure.code == AssetDiagnosticCode::TypeMismatch);

    SystemCookOut none(scene.env.allocator);
    auto missing = scene.Cook(none, nullptr);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::InvalidArgument);
}

// slot이 고른 이미터 버전이 없으면 MissingDependency(related = 이미터 id, 오류 NotFound)다.
TEST(PlumeSystemCook_MissingEmitterVersion) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.separateEmitter = true;
    shape.slotVersion = SystemCookVersion(SystemCookMissingVersionLow);
    scene.Build(shape);
    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    auto cooked = scene.Cook(out, &opener);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::NotFound);
    CHECK(out.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(out.failure.related == SystemCookId(SystemCookEmitterLow));
    CHECK(opener.opened == 0);
}

// 이미터 참조가 빈 slot은 MissingDependency(오류 NotFound, related 없음)다. 다른 타입 객체 참조는
// Registry가 TypeMismatch로 거절하므로 만들 수 없다(처리기 분기는 방어용).
TEST(PlumeSystemCook_EmptyEmitterSlot) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.emptySlot = true;
    scene.Build(shape);
    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    auto cooked = scene.Cook(out, &opener);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::NotFound);
    CHECK(out.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(out.failure.related.IsNull());
    CHECK(opener.opened == 0);
}

// 패키지 쓰기가 실패해도 에디터 시스템의 compiled는 되돌아오고 쓰기 오류를 돌려준다.
TEST(PlumeSystemCook_WriteFailureRestores) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    const BulkDataRef before = SystemCookSetEditorCompiled(scene);
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut out(scene.env.allocator);
    SystemCookFailingSink failing;
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    context.sink = &failing;
    auto cooked = scene.processor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::IoError);
    CHECK(SystemCookSameRef(SystemCookEditorCompiled(scene), before));
}

// 너겟: 첫 쿠킹이 저장하고 두 번째가 적중하며 같은 쿠킹 패키지다. 대조 쿠킹은 같은 결과라 성공한다.
TEST(PlumeSystemCook_NuggetHitAndVerify) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    SystemCookNuggets nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut first(scene.env.allocator);
    REQUIRE(scene.Cook(first, &opener, &nuggets.cache));
    CHECK(nuggets.cache.Stats().stored == 1);
    const uint64 hits = nuggets.Hits();

    SystemCookOut second(scene.env.allocator);
    REQUIRE(scene.Cook(second, &opener, &nuggets.cache));
    CHECK(nuggets.Hits() == hits + 1);
    CHECK(SystemCookSame(first.sink.Bytes(), second.sink.Bytes()));

    SystemCookOut verified(scene.env.allocator);
    REQUIRE(scene.Cook(verified, &opener, &nuggets.cache, true));
    CHECK(SystemCookSame(first.sink.Bytes(), verified.sink.Bytes()));
}

// 너겟 캐시: 없음 → 저장 → 같은 원소 적중. 대조는 Find가 늘 없음이고, 같은 키의 다른 원소면
// 불일치, 같은 원소면 일치다.
TEST(PlumeSystemCook_NuggetCompileCache) {
    SystemAllocator allocator;
    SystemCookNuggets nuggets(allocator);
    REQUIRE(nuggets.ready);
    const ContentHash key = SystemCookKey(SystemCookKeySeed);
    const PlumeCompileCacheEntry entry = SystemCookEntry(SystemCookFormatByte);
    PlumeNuggetCompileCache cache(allocator, nuggets.cache, PlumeSystemCookProcessorId, false);
    auto missing = cache.Find(key);
    REQUIRE(missing);
    CHECK(!missing.Value().HasValue());
    REQUIRE(cache.Store(key, entry));
    auto found = cache.Find(key);
    REQUIRE(found);
    REQUIRE(found.Value().HasValue());
    CHECK(SystemCookSame(found.Value()->format.View(), entry.format.View()));
    CHECK(SystemCookSame(found.Value()->messages.View(), entry.messages.View()));
    CHECK(cache.Hits() == 1);
    CHECK(cache.FirstError() == ErrorCode::None);

    PlumeNuggetCompileCache same(allocator, nuggets.cache, PlumeSystemCookProcessorId, true);
    auto verifyFind = same.Find(key);
    REQUIRE(verifyFind);
    CHECK(!verifyFind.Value().HasValue());
    REQUIRE(same.Store(key, entry));
    CHECK(!same.Mismatched());

    PlumeNuggetCompileCache other(allocator, nuggets.cache, PlumeSystemCookProcessorId, true);
    REQUIRE(other.Store(key, SystemCookEntry(SystemCookOtherByte)));
    CHECK(other.Mismatched());
}

// 설정 키: 버전 묶음의 값 하나를 바꾸면 키가 다르고, 처리기 설정 키는 지금 묶음이다.
TEST(PlumeSystemCook_SettingsKeyVersions) {
    const PlumeSystemCookVersions current = CurrentPlumeSystemCookVersions();
    CHECK(current.compiler != 0 && current.compiledFormat != 0 && current.vmFormat != 0 &&
          current.vmOpTable != 0 && current.cutoutBake != 0 && current.meshLodCache != 0);
    const ContentHash base = SystemCookSettingsKey(current);
    uint32 PlumeSystemCookVersions::* const fields[] = {
        &PlumeSystemCookVersions::compiler,   &PlumeSystemCookVersions::compiledFormat,
        &PlumeSystemCookVersions::vmFormat,   &PlumeSystemCookVersions::vmOpTable,
        &PlumeSystemCookVersions::cutoutBake, &PlumeSystemCookVersions::meshLodCache};
    for (uint32 PlumeSystemCookVersions::* const field : fields) {
        PlumeSystemCookVersions changed = current;
        ++(changed.*field);
        CHECK(!(SystemCookSettingsKey(changed) == base));
    }

    SystemAllocator allocator;
    PlumeSystemCookProcessor processor(allocator);
    AssetIndexEntry entry(allocator);
    NuggetKeyWriter writer;
    processor.WriteSettingsKey(writer, entry);
    auto written = writer.Finish();
    REQUIRE(written);
    CHECK(written.Value() == base);
}

// 등록: 처리기 표에서 PlumeSystem이 이 처리기를 찾고, null state는 InvalidArgument다.
TEST(PlumeSystemCook_Registers) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterPlumeSystemCookProcessor(&scene.processor, table));
    auto found = table.Find(TypeIdOf<PlumeSystem>());
    REQUIRE(found);
    CHECK(found.Value() == &scene.processor);
    auto failed = RegisterPlumeSystemCookProcessor(nullptr, table);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::InvalidArgument);
}

// Build 의존 hook: 시스템(그래프)·이미터(버전 그래프와 버전 인라인 스크립트)·스크립트(버전
// 그래프)의 호출 대상이 정렬·중복 제거·자기 제외 목록이다. 호출이 없으면 비어 있다.
TEST(PlumeSystemCook_BuildDependencyHooks) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    const AssetId systemCalls[] = {
        SystemCookId(SystemCookCallLowA), SystemCookId(SystemCookCallLowB),
        SystemCookId(SystemCookCallLowA), SystemCookId(SystemCookSystemLow)};
    const AssetId scriptCalls[] = {SystemCookId(SystemCookCallLowD),
                                   SystemCookId(SystemCookScriptLow)};
    const AssetId inlineCalls[] = {SystemCookId(SystemCookCallLowC)};
    SystemCookShape shape;
    shape.separateEmitter = true;
    shape.systemCalls = Span<const AssetId>(systemCalls);
    shape.scriptCalls = Span<const AssetId>(scriptCalls);
    shape.inlineCalls = Span<const AssetId>(inlineCalls);
    scene.Build(shape);

    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(hooks, tokens));

    AssetDependencySink systemSink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.system,
                                           TypeIdOf<PlumeSystem>(),
                                           SystemCookId(SystemCookSystemLow), systemSink));
    REQUIRE(systemSink.Dependencies().Size() == 2);
    CHECK(systemSink.Dependencies()[0].asset == SystemCookId(SystemCookCallLowB));
    CHECK(systemSink.Dependencies()[1].asset == SystemCookId(SystemCookCallLowA));

    AssetDependencySink emitterSink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.emitter,
                                           TypeIdOf<PlumeEmitter>(),
                                           SystemCookId(SystemCookEmitterLow), emitterSink));
    REQUIRE(emitterSink.Dependencies().Size() == 2);
    CHECK(emitterSink.Dependencies()[0].asset == SystemCookId(SystemCookScriptLow));
    CHECK(emitterSink.Dependencies()[1].asset == SystemCookId(SystemCookCallLowC));

    AssetDependencySink scriptSink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.script,
                                           TypeIdOf<PlumeScript>(),
                                           SystemCookId(SystemCookScriptLow), scriptSink));
    REQUIRE(scriptSink.Dependencies().Size() == 1);
    CHECK(scriptSink.Dependencies()[0].asset == SystemCookId(SystemCookCallLowD));

    SystemCookScene bare;
    REQUIRE(bare.ready);
    SystemCookShape none;
    none.callScript = false;
    bare.Build(none);
    AssetTypeHookTable bareHooks(bare.env.allocator, bare.env.types);
    Array<AssetTypeHookRegistration> bareTokens(bare.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(bareHooks, bareTokens));
    AssetDependencySink empty(bare.env.allocator);
    REQUIRE(bareHooks.CollectBuildDependencies(bare.Objects(), bare.Access(), bare.system,
                                               TypeIdOf<PlumeSystem>(),
                                               SystemCookId(SystemCookSystemLow), empty));
    CHECK(empty.Dependencies().IsEmpty());
}

} // namespace rocks::plume_system_cook_test

#endif
