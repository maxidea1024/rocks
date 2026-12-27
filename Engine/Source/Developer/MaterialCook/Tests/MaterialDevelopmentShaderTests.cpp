#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <DevelopmentShaderProvider/DevelopmentShaderProvider.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ShaderCompiler/ShaderLibraryReloader.h>

// 개발 머티리얼 셰이더 공급 시험이다(Docs/Design/MaterialSystem 11.6절 SP-AS6 "MDS-1 세부" 시험
// 2·3항): binding Collect, reloader Rebuild의 묶음 빼기, 공급자 다시 만들기 스레드와 묶음 상태.
// 실제 컴파일이라 워커·도구 저장소가 없으면 SKIP이다.
namespace rocks::material_cook_test {

namespace {

constexpr StringView DevelopmentFormatId = "D3D12_SM6";
// 공급자 다시 만들기 통지를 기다리는 상한(ms)이다(판정은 통지 — 상한은 끝나지 않는 시험을
// 막는다. 첫 실행은 너겟 없이 pass를 모두 컴파일한다).
constexpr uint32 MaterialRebuildWaitLimitMilliseconds = 600'000;
// 깨진 묶음의 셰이더 집합 id를 좋은 묶음과 다르게 하는 byte 값이다(묶음 id = 앞 8 byte).
constexpr uint8 BrokenSetIdMarker = 0x5a;
// 깨진 묶음의 원문 끝에 붙이는 HLSL이 아닌 줄이다.
constexpr StringView BrokenSourceTail = "\nthis line is not HLSL;\n";

// 받은 묶음을 바로 snapshot 사본으로 담는다(원천의 빌린 값은 Add 동안만 유효하다).
class SnapshotSink final : public shader::MaterialShaderBundleSink {
public:
    explicit SnapshotSink(shader::DevelopmentMaterialBundleSnapshot& snapshot) noexcept
        : snapshot_(snapshot) {
    }

    Result<void> Add(const shader::MaterialShaderBundle& bundle) noexcept override {
        return snapshot_.Add(bundle);
    }

    Result<void> Report(const CookDiagnostic&) noexcept override {
        ++reports;
        return Result<void>::Success();
    }

    uint32 reports = 0;

private:
    shader::DevelopmentMaterialBundleSnapshot& snapshot_;
};

// 쿠킹한 시험 머티리얼(사용 대상 StaticMesh)의 묶음과 같은 묶음의 깨진 사본이다.
struct DevelopmentBundles {
    explicit DevelopmentBundles(Allocator& allocator) noexcept
        : good(allocator), broken(allocator) {
    }

    shader::DevelopmentMaterialBundleSnapshot good;
    // 좋은 묶음 + 깨진 묶음(다른 집합 id, 원문 끝에 HLSL이 아닌 줄)이다.
    shader::DevelopmentMaterialBundleSnapshot broken;
    uint64 goodId = 0;
    uint64 brokenId = 0;
};

// 깨진 묶음의 원문에서 HLSL이 아닌 줄의 번호(1부터)다. 좋은 원문 뒤에 BrokenSourceTail이 붙는다.
uint32 BrokenLine(const DevelopmentBundles& bundles) noexcept {
    const StringView source = bundles.good.Bundles()[0]->source.View();
    uint32 line = 2;
    for (usize index = 0; index < source.ByteCount(); ++index) {
        line += source.Data()[index] == '\n' ? 1u : 0u;
    }

    return line;
}

// 깨진 묶음 목록에서 묶음 id가 id인 것이다.
const SharedPtr<const shader::DevelopmentMaterialBundle>*
FindBundle(const DevelopmentBundles& bundles, uint64 id) noexcept {
    for (const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle :
         bundles.broken.Bundles()) {
        if (shader::MaterialShaderBundleId(bundle->shaderSetId) == id) {
            return &bundle;
        }
    }

    return nullptr;
}

// StaticMesh의 불투명 PS 하나와 없는 셰이더 하나의 명령 수를 묻는다. 실패하면 null이다.
SharedPtr<const shader::ShaderStatisticsRequest>
MakeStatisticsRequest(Allocator& allocator,
                      const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle) noexcept {
    auto request = SharedPtr<shader::ShaderStatisticsRequest>::TryMake(allocator, allocator);
    if (!request) {
        return nullptr;
    }

    request.Value()->bundle = bundle;
    request.Value()->renderPaths = shader::AllShaderRenderPaths;
    const shader::MaterialShaderSlot opaque{
        .types = {render::GBufferPixelType.hash, render::ForwardOpaquePixelType.hash},
        .vertexInputType = render::StaticMeshVertexInputName.hash};
    if (!request.Value()->slots.TryPushBack(opaque) ||
        !request.Value()->slots.TryPushBack(shader::MaterialShaderSlot{})) {
        return nullptr;
    }

    return SharedPtr<const shader::ShaderStatisticsRequest>(Move(request.Value()));
}

// requests의 답이 모두 올 때까지 기다린다.
bool WaitForAnswers(
    const shader::DevelopmentShaderStatisticsTable& table,
    Span<const SharedPtr<const shader::ShaderStatisticsRequest>> requests) noexcept {
    for (;;) {
        const uint64 seen = table.Revision();
        bool isAnswered = true;
        for (const SharedPtr<const shader::ShaderStatisticsRequest>& request : requests) {
            isAnswered = isAnswered && table.Find(*request);
        }

        if (isAnswered) {
            return true;
        }

        if (!table.WaitForChange(seen, MaterialRebuildWaitLimitMilliseconds)) {
            return false;
        }
    }
}

// 생성 원문의 line을 가리키는 오류가 있는지다.
bool HasErrorAt(Span<const shader::ShaderDiagnostic> diagnostics, uint32 line) noexcept {
    for (const shader::ShaderDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == shader::ShaderDiagnosticSeverity::Error &&
            diagnostic.line == line &&
            diagnostic.virtualPath.View() == "/Engine/Generated/Material.rsh") {
            return true;
        }
    }

    return false;
}

// 워커·도구가 없으면 이유를 돌려준다(null이면 준비됨).
const char* CompileSkipReason(shader_source_test::Fixture& work, const char* name) noexcept {
    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        return "no ShaderCompileWorker";
    }

    if (!work.Make(name)) {
        return "cannot make the work folder";
    }

    if (!manager_test::ToolsReady(worker, work)) {
        return "shader tool store is not bootstrapped";
    }

    return nullptr;
}

// 시험 머티리얼을 쿠킹하고 binding Collect로 묶음을 받는다. 그동안 전역 원천은 다른 binding(빈
// 표)을 쥐고 있다 — 구독자 Collect가 막히지 않고 자기 binding을 쓰는지 본다(MDS3).
bool MakeDevelopmentBundles(ProcessorScene& scene, const shader::ShaderTypeRegistry& registry,
                            const shader::ShaderFormatSnapshot& format,
                            DevelopmentBundles& out) noexcept {
    if (!scene.UseFormat(shader::MakeShaderFormatFacts(format.definition), "D3D12")) {
        return false;
    }

    const bool usage = asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        });
    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut cooked(scene.env.allocator);
    if (!usage || !scene.Cook(cooked, nullptr, false, &table)) {
        return false;
    }

    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);

    MaterialShaderBundleTable globalTable(scene.env.allocator);
    MaterialShaderBundles& global = MaterialCookShaderBundles();
    if (!global.Bind(&globalTable, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats))) {
        return false;
    }

    MaterialShaderBundleBinding binding;
    binding.table = &table;
    binding.formats = Span<const shader::ShaderFormatFacts>(scene.formats);
    SnapshotSink sink(out.good);
    const bool collected = CollectMaterialShaderBundles(binding, request, registry, sink).IsOk();
    global.Unbind();
    if (!collected || sink.reports != 0 || out.good.Bundles().Size() != 1) {
        return false;
    }

    const shader::DevelopmentMaterialBundle& good = *out.good.Bundles()[0];
    out.goodId = shader::MaterialShaderBundleId(good.shaderSetId);
    shader::MaterialShaderBundle broken = good.View();
    for (usize index = 0; index < sizeof(uint64); ++index) {
        broken.shaderSetId.bytes[index] = BrokenSetIdMarker;
    }

    out.brokenId = shader::MaterialShaderBundleId(broken.shaderSetId);
    String source(scene.env.allocator);
    if (!source.TryAssign(good.source.View()) || !source.TryAppend(BrokenSourceTail)) {
        return false;
    }

    broken.materialSource = source.View();
    return out.goodId != out.brokenId && out.broken.Add(good.View()) && out.broken.Add(broken);
}

bool LoadDevelopmentRegistry(shader::ShaderTypeRegistry& registry) noexcept {
    return registry.Register(render::RendererShaderTypes()) &&
           registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()) &&
           registry.Freeze();
}

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// reloader Rebuild: 만들지 않은 형식 NotFound, Engine reloader InvalidArgument, 묶음 추가
// Rebuilt·받아들인 묶음, 같은 묶음 Unchanged, 깨진 묶음은 그것만 빠지고(JobFailed·진단) 좋은 묶음은
// 그대로, 빈 묶음은 다시 비운다. 원천 구독자의 binding Collect는 전역 원천이 Bind된 동안에도 돈다.
TEST(MaterialCook_DevelopmentRebuildLeavesOutBrokenBundles) {
    shader_source_test::Fixture work;
    if (const char* skip = CompileSkipReason(work, "materialdevrebuild")) {
        printf("[SKIP] MaterialCook_DevelopmentRebuildLeavesOutBrokenBundles: %s\n", skip);
        return;
    }

    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderFormatSnapshot format(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, DevelopmentFormatId,
                                             format));
    shader::ShaderTypeRegistry registry(allocator);
    REQUIRE(LoadDevelopmentRegistry(registry));
    ProcessorScene scene;
    REQUIRE(scene.ready);
    DevelopmentBundles bundles(allocator);
    REQUIRE(MakeDevelopmentBundles(scene, registry, format, bundles));

    char engine[manager_test::ManagerPathBytes];
    REQUIRE(shader_source_test::RepositoryShaderDirectory(engine, sizeof(engine)));
    shader::ShaderSourceTree tree(allocator);
    REQUIRE(tree.Mount("/Engine", StringView(engine)));
    manager_test::KeyEnv keys;
    REQUIRE(keys.registered);
    char worker[manager_test::ManagerPathBytes];
    REQUIRE(manager_test::WorkerExecutable(worker));
    char workRoot[manager_test::ManagerPathBytes];
    REQUIRE(snprintf(workRoot, sizeof(workRoot), "%s/Work", work.Path()) > 0);
    shader::ShaderCompileManagerConfig config;
    config.allocator = &allocator;
    config.tree = &tree;
    config.reflection = keys.Reflection();
    config.workerExecutable = StringView(worker);
    config.workRoot = StringView(workRoot);
    shader::ShaderCompileManager manager(config);
    REQUIRE(manager.Start());

    shader::ShaderLibraryReloaderDesc desc;
    desc.allocator = &allocator;
    desc.registry = &registry;
    desc.library = shader::ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.formatDirectory = StringView(shader::ShaderFormatDirectory);
    shader::ShaderLibraryReloader project(desc);
    shader::ShaderLibraryReloaderDesc engineDesc = desc;
    engineDesc.library = shader::ShaderLibraryKind::Engine;
    shader::ShaderLibraryReloader engineLibraries(engineDesc);

    Array<shader::MaterialShaderBundle> good(allocator);
    REQUIRE(bundles.good.Views(DevelopmentFormatId, good));
    Array<shader::MaterialShaderBundle> mixed(allocator);
    REQUIRE(bundles.broken.Views(DevelopmentFormatId, mixed));
    shader::ShaderBundleRebuildReport report(allocator);
    CHECK(project.Rebuild(DevelopmentFormatId, good.View(), report).Error() == ErrorCode::NotFound);
    CHECK(engineLibraries.Rebuild(DevelopmentFormatId, good.View(), report).Error() ==
          ErrorCode::InvalidArgument);

    shader::ShaderLibraryCookReport built(allocator);
    REQUIRE(project.Build(DevelopmentFormatId, built));
    CHECK(project.Revision(DevelopmentFormatId) == 1);
    Array<uint64> ready(allocator);
    REQUIRE(project.ReadyBundles(DevelopmentFormatId, ready));
    CHECK(ready.IsEmpty());

    // 1. 좋은 묶음: 라이브러리에 그 묶음의 Forward+ 항목이 생긴다.
    REQUIRE(project.Rebuild(DevelopmentFormatId, good.View(), report));
    for (const shader::ShaderDiagnostic& diagnostic : report.diagnostics) {
        fprintf(stderr, "%.*s\n", static_cast<int>(diagnostic.message.ByteCount()),
                diagnostic.message.Data());
    }

    REQUIRE(report.outcome == shader::ShaderReloadOutcome::Rebuilt);
    CHECK(report.dropped.IsEmpty());
    CHECK(project.Revision(DevelopmentFormatId) == 2);
    CHECK(project.ContainsReadyBundle(DevelopmentFormatId, bundles.goodId));
    REQUIRE(project.ReadyBundles(DevelopmentFormatId, ready));
    REQUIRE(ready.Size() == 1);
    CHECK(ready[0] == bundles.goodId);
    Array<uint8> library(allocator);
    REQUIRE(project.CopyLibrary(DevelopmentFormatId, library));
    shader::ShaderLibraryView view;
    REQUIRE(view.Open(library.View()));
    shader::ShaderLibraryEntry entry;
    CHECK(view.Find(shader::ShaderLibraryKey{bundles.goodId,
                                             shader::ShaderTypeNameHash("ForwardOpaquePixel"),
                                             render::StaticMeshVertexInputName.hash, 0},
                    entry));
    uint32 shaders = 0;
    for (uint32 index = 0; index < view.EntryCount(); ++index) {
        shaders += view.Entry(index).key.bundleId == bundles.goodId ? 1u : 0u;
    }

    REQUIRE(report.compiled.Size() == 1);
    CHECK(report.compiled[0].bundleId == bundles.goodId);
    CHECK(report.compiled[0].shaders == shaders);

    // 2. 같은 묶음은 byte가 같다.
    REQUIRE(project.Rebuild(DevelopmentFormatId, good.View(), report));
    CHECK(report.outcome == shader::ShaderReloadOutcome::Unchanged);
    CHECK(project.Revision(DevelopmentFormatId) == 2);

    // 3. 깨진 묶음은 그것만 빠진다(좋은 묶음은 남아 byte가 그대로다).
    REQUIRE(project.Rebuild(DevelopmentFormatId, mixed.View(), report));
    CHECK(report.outcome == shader::ShaderReloadOutcome::Unchanged);
    // byte가 그대로여도 수는 알린다.
    REQUIRE(report.compiled.Size() == 1);
    CHECK(report.compiled[0].shaders == shaders);
    REQUIRE(report.dropped.Size() == 1);
    CHECK(report.dropped[0].bundleId == bundles.brokenId);
    CHECK(report.dropped[0].reason == shader::ShaderBundleDropReason::JobFailed);
    CHECK(report.failedJobs > 0);
    CHECK(!report.diagnostics.IsEmpty());
    CHECK(HasErrorAt(report.dropped[0].diagnostics.View(), BrokenLine(bundles)));
    CHECK(project.ContainsReadyBundle(DevelopmentFormatId, bundles.goodId));
    CHECK(!project.ContainsReadyBundle(DevelopmentFormatId, bundles.brokenId));

    // 4. 정점 입력이 하나도 없는 묶음은 컴파일 실패는 아니지만 항목이 없어 NoShaders로 빠진다(받아
    // 들이면 렌더러가 오지 않을 항목을 기다린다).
    shader::MaterialShaderBundle unused = good[0];
    unused.vertexInputTypes = {};
    REQUIRE(project.Rebuild(DevelopmentFormatId,
                            Span<const shader::MaterialShaderBundle>(&unused, 1), report));
    REQUIRE(report.dropped.Size() == 1);
    CHECK(report.dropped[0].bundleId == bundles.goodId);
    CHECK(report.dropped[0].reason == shader::ShaderBundleDropReason::NoShaders);
    CHECK(report.compiled.IsEmpty());
    CHECK(report.failedJobs == 0);
    CHECK(!project.ContainsReadyBundle(DevelopmentFormatId, bundles.goodId));
    REQUIRE(project.Rebuild(DevelopmentFormatId, good.View(), report));
    CHECK(report.dropped.IsEmpty());
    const uint64 revision = project.Revision(DevelopmentFormatId);

    // 5. 빈 묶음은 다시 비운다.
    REQUIRE(
        project.Rebuild(DevelopmentFormatId, Span<const shader::MaterialShaderBundle>(), report));
    CHECK(report.outcome == shader::ShaderReloadOutcome::Rebuilt);
    CHECK(project.Revision(DevelopmentFormatId) == revision + 1);
    REQUIRE(project.ReadyBundles(DevelopmentFormatId, ready));
    CHECK(ready.IsEmpty());
}

// 공급자: 올리기 전 Unknown, Project 요청 전 올린 묶음은 Pending, 첫 Project 요청은 묶음 없이
// 만들고(revision 1) 다시 만들기 스레드가 snapshot을 넣는다(통지 — 좋은 묶음 Ready·깨진 묶음
// Failed·revision 2), 깨진 묶음을 뺀 snapshot을 올리면 그 묶음은 Unknown이다.
// 셰이더 명령 수의 물음(ShaderSystem 16.3절 SSD104)에는 만들 머티리얼이 없을 때 답하고, 공급자가
// 멈추면 답하는 쪽이 없다고 알린다.
TEST(MaterialCook_DevelopmentProviderCompilesPublishedBundles) {
    shader_source_test::Fixture work;
    if (const char* skip = CompileSkipReason(work, "materialdevprovider")) {
        printf("[SKIP] MaterialCook_DevelopmentProviderCompilesPublishedBundles: %s\n", skip);
        return;
    }

    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderFormatSnapshot format(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, DevelopmentFormatId,
                                             format));
    render::EngineShaderHost host(allocator);
    REQUIRE(host.Registry().Register(render::RendererShaderTypes()));
    REQUIRE(host.Registry().RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(host.Freeze());
    ProcessorScene scene;
    REQUIRE(scene.ready);
    DevelopmentBundles bundles(allocator);
    REQUIRE(MakeDevelopmentBundles(scene, host.Registry(), format, bundles));

    shader::DevelopmentMaterialBundleTable table;
    shader::DevelopmentShaderProviderOptions options;
    options.watchSources = false;
    options.materialBundles = &table;
    shader::DevelopmentShaderStatisticsTable statistics(allocator);
    options.shaderStatistics = &statistics;
    auto created = shader::DevelopmentShaderProvider::TryCreate(allocator, host, options);
    REQUIRE(created);
    shader::DevelopmentShaderProvider& provider = *created.Value();
    CHECK(!statistics.IsServed());
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.goodId) ==
          render::MaterialBundleProvision::Unknown);

    // 스레드가 뜨기 전(첫 Project 요청 전)이라 상태가 경합 없이 Pending이다.
    auto mixed =
        SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    REQUIRE(mixed);
    for (const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle :
         bundles.broken.Bundles()) {
        REQUIRE(mixed.Value()->AddShared(bundle));
    }

    REQUIRE(table.Publish(mixed.Value()));
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.goodId) ==
          render::MaterialBundleProvision::Pending);

    render::ShaderSetDesc setDesc;
    setDesc.allocator = &allocator;
    setDesc.registry = &host.Registry();
    setDesc.library = shader::ShaderLibraryKind::Project;
    setDesc.formatId = DevelopmentFormatId;
    render::ShaderSet set(setDesc);
    render::ShaderProvisionRequest request;
    request.formatId = DevelopmentFormatId;
    request.library = shader::ShaderLibraryKind::Project;
    request.registry = &host.Registry();
    REQUIRE(provider.RequestLibrary(request, set));
    CHECK(provider.LibraryRevision(DevelopmentFormatId, shader::ShaderLibraryKind::Project) >= 1);

    render::ShaderReloadNotice notice;
    REQUIRE(provider.WaitForReload(0, MaterialRebuildWaitLimitMilliseconds, notice));
    CHECK(!notice.succeeded);
    CHECK(notice.failedJobs > 0);
    CHECK(notice.changedFormats == 1);
    CHECK(provider.ProcessedMaterialGeneration() == 1);
    CHECK(provider.LibraryRevision(DevelopmentFormatId, shader::ShaderLibraryKind::Project) == 2);
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.goodId) ==
          render::MaterialBundleProvision::Ready);
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.brokenId) ==
          render::MaterialBundleProvision::Failed);
    const shader::DevelopmentMaterialResultsCurrent judged = table.Results();
    CHECK(judged.revision == 1 && table.ResultsRevision() == 1);
    REQUIRE(judged.results && judged.results->Failures().Size() == 1);
    const shader::DevelopmentMaterialFailure* broken =
        judged.results->FindFailure(DevelopmentFormatId, bundles.brokenId);
    REQUIRE(broken != nullptr);
    CHECK(broken->reason == shader::ShaderBundleDropReason::JobFailed);
    CHECK(HasErrorAt(broken->diagnostics.View(), BrokenLine(bundles)));
    CHECK(judged.results->FindFailure(DevelopmentFormatId, bundles.goodId) == nullptr);
    CHECK(judged.results->ShaderCount(DevelopmentFormatId, bundles.goodId) > 0);
    CHECK(judged.results->ShaderCount(DevelopmentFormatId, bundles.brokenId) == 0);

    // 실패한 묶음이 있으면 원문을 고칠 때마다 다시 만든다. 라이브러리에 없는 묶음이 읽는 파일인지는
    // 알 수 없다.
    const StringView changedPath = "/Engine/Custom/CreatedLater.rsh";
    REQUIRE(provider.NotifySourcesChanged(Span<const StringView>(&changedPath, 1), false));
    // 통지 하나는 다시 읽기의 것이고, 그다음이 다시 만들기의 것이다.
    REQUIRE(
        provider.WaitForReload(notice.sequence + 1, MaterialRebuildWaitLimitMilliseconds, notice));
    CHECK(table.ResultsRevision() == 2);
    CHECK(table.Results().results->FindFailure(DevelopmentFormatId, bundles.brokenId) != nullptr);

    auto good = SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    REQUIRE(good);
    REQUIRE(good.Value()->AddShared(bundles.good.Bundles()[0]));
    REQUIRE(table.Publish(good.Value()));
    render::ShaderReloadNotice second;
    REQUIRE(provider.WaitForReload(notice.sequence, MaterialRebuildWaitLimitMilliseconds, second));
    CHECK(second.succeeded);
    CHECK(provider.ProcessedMaterialGeneration() == 2);
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.goodId) ==
          render::MaterialBundleProvision::Ready);
    CHECK(provider.BundleProvision(DevelopmentFormatId, bundles.brokenId) ==
          render::MaterialBundleProvision::Unknown);
    // 고친 뒤의 다시 만들기는 빈 목록을 올린다. 공급자가 멈추면 목록을 놓는다.
    CHECK(table.ResultsRevision() == 3);
    CHECK(table.Results().results && table.Results().results->Failures().IsEmpty());

    CHECK(statistics.IsServed());
    const uint64 client = statistics.AddClient();
    const auto goodRequest = MakeStatisticsRequest(allocator, bundles.good.Bundles()[0]);
    const auto brokenRequest =
        MakeStatisticsRequest(allocator, *FindBundle(bundles, bundles.brokenId));
    REQUIRE(goodRequest && brokenRequest);
    const SharedPtr<const shader::ShaderStatisticsRequest> requests[] = {goodRequest,
                                                                         brokenRequest};
    REQUIRE(statistics.Submit(client, requests));
    REQUIRE(WaitForAnswers(statistics, requests));
    const auto goodAnswer = statistics.Find(*goodRequest);
    REQUIRE(goodAnswer->error == ErrorCode::None && goodAnswer->report.slots.Size() == 2);
    CHECK(goodAnswer->report.slots[0].status == shader::MaterialShaderSlotStatus::Counted);
    // 형식 파일에 없는 렌더 경로도 물은 대로 세므로 앞 후보인 GBuffer 셰이더다.
    CHECK(goodAnswer->report.slots[0].type == render::GBufferPixelType.hash);
    CHECK(goodAnswer->report.slots[0].statistics.instructions > 0);
    CHECK(goodAnswer->report.shaderCount > 0);
    CHECK(goodAnswer->report.slots[1].status == shader::MaterialShaderSlotStatus::Unused);
    const auto brokenAnswer = statistics.Find(*brokenRequest);
    REQUIRE(brokenAnswer->error == ErrorCode::None && brokenAnswer->report.slots.Size() == 2);
    CHECK(brokenAnswer->report.slots[0].status == shader::MaterialShaderSlotStatus::Failed);
    CHECK(!brokenAnswer->report.slots[0].diagnostics.IsEmpty());

    // 원문을 다시 읽으면 답을 버리고 다시 만든다.
    const uint64 answered = statistics.Revision();
    REQUIRE(provider.NotifySourcesChanged(Span<const StringView>(&changedPath, 1), false));
    REQUIRE(statistics.WaitForChange(answered, MaterialRebuildWaitLimitMilliseconds));
    REQUIRE(WaitForAnswers(statistics, requests));
    CHECK(statistics.Find(*goodRequest)->report.slots[0].statistics ==
          goodAnswer->report.slots[0].statistics);
    statistics.RemoveClient(client);
    provider.Shutdown();
    CHECK(!statistics.IsServed());
    CHECK(!table.Results().results);
    table.Reset();
}
#endif

} // namespace rocks::material_cook_test
