#include "LogErrorCapture.h"
#include "RecordingDevice.h"
#include "UtilityShaderLayout.h"
#include "RegistryShaderSet.h"
#include "TerrainTargetShaderLayout.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderTargetResource.h>
#include <RenderBase/TerrainTargetDrawing.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 엔진 호스트 셰이더 연결 시험이다(Docs/Design/RenderBase 9.12절 RR11): 호스트 서비스(등록부·원문
// 디렉터리·공급자·쿠킹 원천 자리), 엔진 묶음 모듈의 등록 → Freeze → 렌더 lane 시작의 엔진 셰이더
// 집합·내장 자원 팩·준비 완료, 등록 누락·Freeze 전·공급자 없음·공급 실패의 진단, 쿠킹 원천 우선과
// NotFound 넘김, Freeze 뒤 엔진 묶음 재시작 실패. 공급자는 등록부의 모든 조합을 가짜 코드로 담은
// 라이브러리를 이 호출 안에서 넘긴다(RegistryShaderSet — 시간에 기대지 않는다).
using namespace rocks;
using namespace rocks::render;
using rocks::render::testing::RecordingDevice;
using rocks::render::testing::RegistryShaderSet;

namespace engine_shader_host_tests_file {

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 요청마다 등록부의 라이브러리를 만들어 넘기는 공급자다. fail이면 공급 실패를 알린다.
class FakeProvider final : public ShaderProvider {
public:
    Result<void> RequestLibrary(const ShaderProvisionRequest& request,
                                ShaderSet& set) noexcept override {
        // 공급자 경로의 Project 요청(MaterialSystem 11.6절 MDS-3 세부)은 따로 센다(빈 Project
        // 라이브러리).
        if (request.library == shader::ShaderLibraryKind::Project) {
            ++projectRequests;
            Array<uint8> project(Allocator_());
            const bool built = RegistryShaderSet::BuildLibrary(Allocator_(), *request.registry,
                                                               project, request.library);
            set.CompleteProvision(built ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::OutOfMemory),
                                  Move(project), StringView());
            return Result<void>::Success();
        }

        ++requests;
        lastFormat = request.formatId;
        Array<uint8> bytes(Allocator_());
        if (fail ||
            !RegistryShaderSet::BuildLibrary(Allocator_(), *request.registry, bytes,
                                             shader::ShaderLibraryKind::Engine, 0, false, fill)) {
            set.CompleteProvision(Result<void>::Failure(ErrorCode::DependencyFailed),
                                  Array<uint8>(Allocator_()), "fake compile failed");
            return Result<void>::Success();
        }

        set.CompleteProvision(Result<void>::Success(), Move(bytes), StringView());
        return Result<void>::Success();
    }

    uint32 requests = 0;
    uint32 projectRequests = 0;
    StringView lastFormat;
    bool fail = false;
    // 바인딩 layout을 채우는 함수다(null이면 빈 layout).
    RegistryShaderSet::LayoutFill fill = nullptr;
};

// 쿠킹 라이브러리 원천이다. 쿠킹 backend는 D3D12 하나(cookedBackend가 거짓이면 Vulkan — 장치
// backend가 쿠킹에 없음), 형식은 D3D12_SM6이다. 형식이 있으면 등록부의 라이브러리, 없으면 NotFound,
// error면 그 오류다.
class FakeCookedSource final : public CookedShaderLibrarySource {
public:
    explicit FakeCookedSource(const shader::ShaderTypeRegistry& registry) noexcept
        : registry_(registry) {
    }

    // previewBackend면 D3D12는 미리보기 backend이고 출시 backend는 Vulkan이다(Renderer 31.10절
    // RS8c2 — 미리보기 backend 장치도 쿠킹 형식을 고른다).
    Span<const graphics::Backend> Backends() const noexcept override {
        return cookedBackend && !previewBackend ? Span<const graphics::Backend>(&d3d12_, 1)
                                                : Span<const graphics::Backend>(&vulkan_, 1);
    }

    Span<const graphics::Backend> PreviewBackends() const noexcept override {
        return cookedBackend && previewBackend ? Span<const graphics::Backend>(&d3d12_, 1)
                                               : Span<const graphics::Backend>();
    }

    Span<const StringView> Formats(graphics::Backend backend) const noexcept override {
        return backend == graphics::Backend::D3D12 && cookedBackend
                   ? Span<const StringView>(&format_, 1)
                   : Span<const StringView>();
    }

    Result<void> ReadLibrary(StringView formatId, shader::ShaderLibraryKind library,
                             Array<uint8>& out) noexcept override {
        ++reads;
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        if (!hasFormat || formatId != StringView("D3D12_SM6")) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // Project 라이브러리(머티리얼 묶음 — Renderer 23.3절): 없음·있음·손상.
        if (library == shader::ShaderLibraryKind::Project) {
            if (project == ProjectLibrary::Missing) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (project == ProjectLibrary::Bundle || project == ProjectLibrary::WrongTypeSet) {
                return RegistryShaderSet::BuildLibrary(Allocator_(), registry_, out, library,
                                                       BundleId,
                                                       project == ProjectLibrary::WrongTypeSet)
                           ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (project == ProjectLibrary::Corrupt) {
                const uint8 garbage[] = {1, 2, 3};
                return out.TryAppend(Span<const uint8>(garbage, sizeof(garbage)))
                           ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return RegistryShaderSet::BuildLibrary(Allocator_(), registry_, out, library)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StringView Problem() const noexcept override {
        return error != ErrorCode::None ? StringView("fake read failure") : StringView();
    }

    enum class ProjectLibrary : uint8 {
        Missing,
        Present,
        // 엔진 조합을 머티리얼 묶음 BundleId로 다시 붙인 항목을 담는다.
        Bundle,
        WrongTypeSet,
        Corrupt
    };

    static constexpr uint64 BundleId = 5;

    uint32 reads = 0;
    ProjectLibrary project = ProjectLibrary::Missing;
    bool hasFormat = true;
    bool cookedBackend = true;
    bool previewBackend = false;
    ErrorCode error = ErrorCode::None;

private:
    const shader::ShaderTypeRegistry& registry_;
    const graphics::Backend d3d12_ = graphics::Backend::D3D12;
    const graphics::Backend vulkan_ = graphics::Backend::Vulkan;
    const StringView format_ = "D3D12_SM6";
};

// 렌더 lane 시작 단계에서 엔진 렌더 자원을 여는 처리기다(9.12절 2항).
class ResourcesProcessor final : public RenderLaneProcessor {
public:
    explicit ResourcesProcessor(const EngineShaderHost& host) noexcept
        : resources(Allocator_()), host_(host) {
    }

    Result<void> OnLaneStart(RenderLaneContext& context) noexcept override {
        return resources.Open(context.Device(), host_);
    }

    void OnLaneStop(RenderLaneContext& context) noexcept override {
        resources.Retire(context.Device());
    }

    EngineRenderResources* EngineResources() noexcept override {
        return offersResources ? &resources : nullptr;
    }

    EngineRenderResources resources;
    // 거짓이면 엔진 렌더 자원을 내놓지 않는 호스트인 척한다.
    bool offersResources = true;

private:
    const EngineShaderHost& host_;
};

RenderLaneConfig InlineConfig(RenderLaneProcessor& processor) noexcept {
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Inline;
    config.processor = &processor;
    config.hangTimeoutMs = 0;
    return config;
}

bool RegisterEngine(shader::ShaderTypeRegistry& registry) noexcept {
    return registry.Register(EngineShaderTypes()) &&
           registry.RegisterVertexInputTypes(EngineVertexInputTypes());
}

// 엔진 시작 경로: 호스트가 등록부를 서비스로 올리면 Engine::Initialize가 시작한 엔진 묶음에서
// RenderBase 모듈이 엔진 셰이더 타입을 넣고, Freeze 뒤 렌더 lane 시작이 집합·팩·준비 완료를
// 만든다. 엔진 종료(엔진 묶음 종료)는 등록을 거두고, 떼면 서비스가 사라진다.
TEST(RenderBase_EngineShaderHostOpensAtLaneStart) {
    ModuleLoader& modules = test::ProcessModules();
    REQUIRE(modules.EngineGroupUsers() == 0);
    EngineShaderHost host(Allocator_());
    CHECK(host.AddSourceDirectory("/Plugin/HostTests", "C:/HostTests/Shaders"));
    CHECK(host.AddSourceDirectory("/Plugin/hosttests", "C:/Other").Error() ==
          ErrorCode::AlreadyExists);
    CHECK(host.AddSourceDirectory("/Engine", "C:/Engine").Error() == ErrorCode::InvalidArgument);
    CHECK(host.AddSourceDirectory("Plugin", "C:/Plugin").Error() == ErrorCode::InvalidArgument);
    CHECK(host.AddSourceDirectory("/Plugin/Empty", "").Error() == ErrorCode::InvalidArgument);
    REQUIRE(host.SourceDirectories().Size() == 1);
    CHECK(host.SourceDirectories()[0].virtualRoot == StringView("/Plugin/HostTests"));
    CHECK(host.SourceDirectories()[0].directory == StringView("C:/HostTests/Shaders"));

    REQUIRE(host.Attach(modules.Services()));
    CHECK(host.Attach(modules.Services()).Error() == ErrorCode::Busy);
    CHECK(modules.Services().Find<EngineShaderHost>() == &host);
    CHECK(modules.Services().Find<shader::ShaderTypeRegistry>() == &host.Registry());
    FakeProvider provider;
    FakeProvider other;
    REQUIRE(host.AttachProvider(provider));
    CHECK(host.AttachProvider(other).Error() == ErrorCode::Busy);
    CHECK(host.Provider() == &provider);
    {
        EngineConfig config;
        config.modules = &modules;
        Engine engine(Allocator_());
        REQUIRE(engine.Initialize(config));
        CHECK(host.Registry().Find(FullscreenTriangleVertexType.hash) != nullptr);
        CHECK(host.Registry().Find(BuiltinMeshVertexType.hash) != nullptr);
        CHECK(host.Registry().FindVertexInputType(BuiltinVertexInputName.hash) != nullptr);
        CHECK(!host.IsFrozen());

        RecordingDevice device(Allocator_());
        {
            // Freeze 전에는 열지 않는다(로더 스레드의 Freeze 자리를 알려 준다).
            EngineRenderResources early(Allocator_());
            CHECK(early.Open(device, host).Error() == ErrorCode::NotReady);
            CHECK(early.Problem().Contains(StringView("not frozen")));
            CHECK(provider.requests == 0);
        }

        REQUIRE(host.Freeze());
        CHECK(host.Freeze());
        CHECK(host.AddSourceDirectory("/Plugin/Late", "C:/Late").Error() == ErrorCode::ScopeClosed);
        CHECK(host.Registry().Register(EngineShaderTypes()).Error() == ErrorCode::ScopeClosed);

        ResourcesProcessor processor(host);
        RenderLane lane(Allocator_(), device);
        REQUIRE(lane.Start(InlineConfig(processor)));
        auto ticket = lane.BeginFrame();
        REQUIRE(ticket);
        CHECK(lane.IsReady());
        CHECK(processor.resources.IsReady() && processor.resources.Builtins().IsReady());
        CHECK(!processor.resources.OpenedFromCookedLibrary());
        CHECK(provider.requests == 1 && provider.lastFormat == StringView("D3D12_SM6"));
        ShaderSet* set = processor.resources.Shaders();
        REQUIRE(set != nullptr);
        CHECK(set->State() == ShaderSetState::Ready);
        // 연 집합은 모두 이 자원의 파이프라인 기록을 쓴다.
        CHECK(set->PipelineLog() == &processor.resources.PipelineLog());
        REQUIRE(processor.resources.ProjectShaders() != nullptr);
        CHECK(processor.resources.ProjectShaders()->PipelineLog() == set->PipelineLog());
        CHECK(set->FindEntry(CopyTexturePixelType.hash).IsOk());
        CHECK(processor.resources.Builtins().ShaderEntries().meshVertex != NoShaderSetEntry);
        CHECK(processor.resources.Problem().IsEmpty());
        lane.AbandonFrame(Move(ticket.Value()));
        CHECK(lane.Shutdown());
        CHECK(!processor.resources.IsReady() && !processor.resources.Builtins().IsReady());
        CHECK(processor.resources.Shaders() == nullptr);
        CHECK(device.PendingRetireCount() == 0);
        CHECK(engine.Shutdown());
    }

    // 엔진 묶음 종료가 RenderBase 등록을 거뒀다(Freeze 뒤에도 거둘 수 있다).
    CHECK(host.Registry().Types().Size() == 0);
    CHECK(host.Registry().VertexInputTypes().Size() == 0);
    host.DetachProvider(other);
    CHECK(host.Provider() == &provider);
    host.DetachProvider(provider);
    CHECK(host.Provider() == nullptr);
    host.Detach(modules.Services());
    CHECK(!host.IsAttached());
    CHECK(modules.Services().Find<EngineShaderHost>() == nullptr);
    CHECK(modules.Services().Find<shader::ShaderTypeRegistry>() == nullptr);
}

// 등록 누락·공급 경로의 진단: fallback 메시 셰이더 타입이 없는 등록부는 집합이 열려도 팩의 fallback
// 셰이더가 없어 NotFound(빠진 이름)이고 준비 완료가 없다. 공급자가 없으면 UnsupportedCapability
// (NoProvider), 공급이 실패하면 DependencyFailed(공급자 진단)다.
TEST(RenderBase_EngineRenderResourcesDiagnoseMissingPieces) {
    RecordingDevice device(Allocator_());
    {
        // 메시 셰이더를 등록하는 모듈이 시작하지 않은 경우다(전체화면 두 타입만 있다).
        EngineShaderHost host(Allocator_());
        const shader::ShaderTypeDesc* const fullscreen[] = {EngineShaderTypes()[0],
                                                            EngineShaderTypes()[1]};
        REQUIRE(host.Registry().Register(fullscreen));
        REQUIRE(host.Freeze());
        FakeProvider provider;
        REQUIRE(host.AttachProvider(provider));
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::NotFound);
        CHECK(resources.Problem().Contains(StringView("builtin resources")));
        CHECK(resources.Problem().Contains(StringView("BuiltinMeshVertex")));
        CHECK(!resources.IsReady() && resources.Shaders() == nullptr);

        // 렌더 lane 시작 단계에서도 같은 오류로 준비 완료가 없다.
        ResourcesProcessor processor(host);
        RenderLane lane(Allocator_(), device);
        REQUIRE(lane.Start(InlineConfig(processor)));
        CHECK(lane.BeginFrame().Error() == ErrorCode::NotFound);
        CHECK(!lane.IsReady() && !processor.resources.IsReady());
        (void)lane.Shutdown();
        host.DetachProvider(provider);
    }

    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::UnsupportedCapability);
        CHECK(resources.Problem().Contains(StringView("NoProvider")));
    }

    FakeProvider provider;
    provider.fail = true;
    REQUIRE(host.AttachProvider(provider));
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::DependencyFailed);
        CHECK(resources.Problem().Contains(StringView("ProviderFailed")));
        CHECK(resources.Problem().Contains(StringView("fake compile failed")));

        // 실패한 집합은 다음 Open이 부수고 다시 연다.
        provider.fail = false;
        REQUIRE(resources.Open(device, host));
        CHECK(resources.IsReady() && resources.Open(device, host).Error() == ErrorCode::Busy);
        resources.Retire(device);
        CHECK(!resources.IsReady());
    }

    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 쿠킹 원천이 있으면 그 라이브러리가 먼저다. 원천에 형식이 없으면(NotFound) 공급자로 넘어가고, 다른
// 읽기 오류는 그 오류다. 자리는 하나다(Busy).
TEST(RenderBase_EngineRenderResourcesPreferCookedLibraries) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    FakeCookedSource cooked(host.Registry());
    FakeCookedSource second(host.Registry());
    FakeProvider provider;
    REQUIRE(host.AttachCookedLibraries(cooked));
    CHECK(host.AttachCookedLibraries(second).Error() == ErrorCode::Busy);
    REQUIRE(host.AttachProvider(provider));
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        // 엔진·Project 라이브러리를 읽는다(Project는 없음 — 집합 없음, 오류 아님).
        CHECK(resources.OpenedFromCookedLibrary() && cooked.reads == 2 && provider.requests == 0);
        CHECK(resources.Builtins().IsReady());
        CHECK(resources.ProjectShaders() == nullptr);
        resources.Retire(device);
    }

    // 장치 backend(D3D12)가 쿠킹에 없으면 공급자 경로다(ShaderSystem SSD16) — 원천을 읽지 않는다.
    cooked.cookedBackend = false;
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        CHECK(!resources.OpenedFromCookedLibrary() && cooked.reads == 2 && provider.requests == 1);
        CHECK(resources.FormatId() == StringView("D3D12_SM6"));
        // 공급자 경로는 Project 집합도 공급자로 연다(MaterialSystem 11.6절 MDS-3 세부).
        CHECK(resources.ProjectShaders() != nullptr && provider.projectRequests == 1);
        resources.Retire(device);
    }

    // 장치 backend(D3D12)가 미리보기 backend면(출시 backend Vulkan) 쿠킹 원천에서 연다(Renderer
    // 31.10절 RS8c2 — 미리보기 backend도 쿠킹 형식이 있다).
    cooked.cookedBackend = true;
    cooked.previewBackend = true;
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        CHECK(resources.OpenedFromCookedLibrary() && cooked.reads == 4 && provider.requests == 1);
        CHECK(resources.FormatId() == StringView("D3D12_SM6"));
        resources.Retire(device);
    }

    // backend는 쿠킹에 있는데 그 형식의 라이브러리가 없으면 공급자로 넘기지 않고 Unsupported다.
    cooked.previewBackend = false;
    cooked.hasFormat = false;
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::Unsupported);
        CHECK(resources.Problem().Contains(StringView("no library of this kind")));
        CHECK(cooked.reads == 5 && provider.requests == 1);
    }

    cooked.hasFormat = true;
    cooked.error = ErrorCode::Cancelled;
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::Cancelled);
        CHECK(resources.Problem().Contains(StringView("cooked shader library")));
        CHECK(resources.Problem().Contains(StringView("fake read failure")));
        CHECK(provider.requests == 1);
    }

    host.DetachCookedLibraries(second);
    CHECK(host.CookedLibraries() == &cooked);
    host.DetachCookedLibraries(cooked);
    CHECK(host.CookedLibraries() == nullptr);
    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 쿠킹 Project 라이브러리(머티리얼 셰이더 묶음 — Docs/Design/Renderer 23.3절 RS0b1): 있으면 Project
// 집합을 함께 열고(엔진 타입만 등록한 등록부는 빈 집합), 없으면 집합 없음, 손상이면 Open 실패이고
// 엔진 집합도 놓는다.
TEST(RenderBase_EngineRenderResourcesOpenProjectLibrary) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    FakeCookedSource cooked(host.Registry());
    REQUIRE(host.AttachCookedLibraries(cooked));
    cooked.project = FakeCookedSource::ProjectLibrary::Present;
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        ShaderSet* project = resources.ProjectShaders();
        REQUIRE(project != nullptr);
        CHECK(project != resources.Shaders());
        CHECK(project->State() == ShaderSetState::Ready && project->EntryCount() == 0);
        resources.Retire(device);
        CHECK(resources.ProjectShaders() == nullptr);
    }

    // 머티리얼 묶음 항목이 든 Project 집합: 묶음 id로 찾고 엔진 집합 조회(묶음 0)와 섞이지 않는다.
    // lease가 남은 채 Retire한 뒤 다시 열어도 옛 집합은 lease가 풀릴 때까지 산다.
    cooked.project = FakeCookedSource::ProjectLibrary::Bundle;
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        ShaderSet* project = resources.ProjectShaders();
        REQUIRE(project != nullptr && project->EntryCount() > 0);
        const shader::ShaderLibraryKey first = project->Library().Entry(0).key;
        CHECK(first.bundleId == FakeCookedSource::BundleId);
        CHECK(project->FindMaterialEntry(FakeCookedSource::BundleId, first.nameHash,
                                         first.vertexInputType, first.permutationId));
        CHECK(project->FindEntry(first.nameHash, first.vertexInputType, first.permutationId)
                  .Error() == ErrorCode::NotFound);
        // 묶음 조회와 채택 묶음 게시(MaterialSystem 11.6절 MDS-3 세부 — 쿠킹은 Cooked)다.
        CHECK(project->ContainsBundle(FakeCookedSource::BundleId) &&
              !project->ContainsBundle(FakeCookedSource::BundleId + 1) &&
              !resources.Shaders()->ContainsBundle(FakeCookedSource::BundleId));
        CHECK(host.ProjectBundles().Source() == ProjectBundleSource::Cooked &&
              host.ProjectBundles().Contains(FakeCookedSource::BundleId) &&
              host.ProjectBundles().BundleCount() == 1);
        REQUIRE(project->TryAcquireLease());
        resources.Retire(device);
        REQUIRE(resources.Open(device, host));
        CHECK(resources.ProjectShaders() != nullptr && resources.ProjectShaders() != project);
        CHECK(project->LeaseCount() == 1);
        project->ReleaseLease();
        resources.Retire(device);
    }

    cooked.project = FakeCookedSource::ProjectLibrary::WrongTypeSet;
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::DependencyFailed);
        CHECK(resources.Problem().Contains(StringView("TypeSetMismatch")));
    }

    cooked.project = FakeCookedSource::ProjectLibrary::Corrupt;
    {
        EngineRenderResources resources(Allocator_());
        CHECK(resources.Open(device, host).Error() == ErrorCode::DependencyFailed);
        CHECK(resources.Problem().Contains(StringView("project shader set")));
        CHECK(!resources.IsReady() && resources.ProjectShaders() == nullptr);
    }

    host.DetachCookedLibraries(cooked);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 재컴파일하는 공급자다(ShaderSystem 16.3절 SSD76): revision을 시험이 올리고, fail이면 공급 실패다.
class ReloadingProvider final : public ShaderProvider {
public:
    Result<void> RequestLibrary(const ShaderProvisionRequest& request,
                                ShaderSet& set) noexcept override {
        // Project 요청(MDS-3 세부)은 projectBundle이 0이면 빈 라이브러리, 아니면 그 묶음 항목이다.
        if (request.library == shader::ShaderLibraryKind::Project) {
            ++projectRequests;
            Array<uint8> project(Allocator_());
            if (projectFail ||
                !RegistryShaderSet::BuildLibrary(Allocator_(), *request.registry, project,
                                                 request.library, projectBundle)) {
                set.CompleteProvision(Result<void>::Failure(ErrorCode::DependencyFailed),
                                      Array<uint8>(Allocator_()), "fake project failed");
                return Result<void>::Success();
            }

            if (buildsOnRequest && projectRevision == 0) {
                projectRevision = 1;
            }

            set.CompleteProvision(Result<void>::Success(), Move(project), StringView());
            return Result<void>::Success();
        }

        ++requests;
        Array<uint8> bytes(Allocator_());
        if (fail || !RegistryShaderSet::BuildLibrary(Allocator_(), *request.registry, bytes)) {
            set.CompleteProvision(Result<void>::Failure(ErrorCode::DependencyFailed),
                                  Array<uint8>(Allocator_()), "fake reload failed");
            return Result<void>::Success();
        }

        if (buildsOnRequest && revision == 0) {
            revision = 1;
        }

        set.CompleteProvision(Result<void>::Success(), Move(bytes), StringView());
        return Result<void>::Success();
    }

    uint64 LibraryRevision(StringView formatId,
                           shader::ShaderLibraryKind library) const noexcept override {
        if (formatId != StringView("D3D12_SM6")) {
            return 0;
        }

        return library == shader::ShaderLibraryKind::Engine ? revision : projectRevision;
    }

    static constexpr uint64 BundleId = 7;

    uint32 requests = 0;
    uint64 revision = 1;
    bool fail = false;
    uint32 projectRequests = 0;
    uint64 projectRevision = 1;
    uint64 projectBundle = 0;
    bool projectFail = false;
    // 아직 만들지 않은 형식(revision 0)을 첫 요청에서 만들어 1로 올린다(개발 공급자와 같다).
    bool buildsOnRequest = false;
};

namespace {

// 파이프라인을 만드는 데 쓴 셰이더의 mip 도우미를 렌더 target으로 돌리는 lane이다.
struct MipLaneRig {
    MipLaneRig() noexcept : host(Allocator_()), processor(host), device(Allocator_()) {
        provider.fill = &testing::FillUtilityLayout;
        device.SetPixelFormatCaps(
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::RenderTarget |
            graphics::PixelFormatCaps::StorageWrite | graphics::PixelFormatCaps::Texture3D |
            graphics::PixelFormatCaps::TextureCube);
        desc.width = 8;
        desc.height = 8;
        desc.mipLevels = 4;
        desc.format = graphics::PixelFormat::RGBA16Float;
        desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    }

    ~MipLaneRig() noexcept {
        CHECK(lane.Shutdown());
        host.DetachProvider(provider);
        CHECK(device.PendingRetireCount() == 0);
    }

    bool Start(RenderLaneMode mode = RenderLaneMode::Inline) noexcept {
        RenderLaneConfig config = InlineConfig(processor);
        config.mode = mode;
        if (!RegisterEngine(host.Registry()) || !host.Freeze() || !host.AttachProvider(provider) ||
            !lane.Start(config)) {
            return false;
        }

        // 첫 프레임 표가 lane 시작을 기다린다.
        auto ticket = lane.BeginFrame();
        if (!ticket) {
            return false;
        }

        lane.AbandonFrame(Move(ticket.Value()));
        auto reserved = lane.ReserveHandle(RenderResourceKind::Texture);
        if (!reserved) {
            return false;
        }

        handle = reserved.Value();
        RenderTargetCreation creation;
        creation.handle = handle;
        creation.desc = desc;
        return lane.PostResource(Move(creation), &CreateRenderTargetOnLane).IsOk() && Finish();
    }

    bool Generate() noexcept {
        RenderTargetMipGeneration generation;
        generation.handle = handle;
        generation.desc = desc;
        return lane.PostResource(Move(generation), &GenerateRenderTargetMipsOnLane).IsOk() &&
               Finish();
    }

    bool Finish() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }

    uint32 CountOps(RecordingDevice::Op op) const noexcept {
        uint32 count = 0;
        for (const RecordingDevice::Call& call : device.Calls()) {
            count += call.op == op ? 1u : 0u;
        }

        return count;
    }

    EngineShaderHost host;
    FakeProvider provider;
    ResourcesProcessor processor;
    RecordingDevice device;
    RenderLane lane{Allocator_(), device};
    graphics::TextureDesc desc;
    RenderHandle handle;
};

} // namespace

// lane 처리기의 엔진 렌더 자원으로 mip을 만든다: compute는 mip마다 dispatch 하나, raster는 pass
// 하나다. 파이프라인은 한 번 만들어 다시 쓴다.
TEST(RenderBase_RenderTargetMipsOnLane) {
    MipLaneRig rig;
    REQUIRE(rig.Start());
    REQUIRE(rig.Generate());
    CHECK(rig.CountOps(RecordingDevice::Op::Dispatch) == 3);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateComputePipeline) == 1);
    REQUIRE(rig.Generate());
    CHECK(rig.CountOps(RecordingDevice::Op::Dispatch) == 6);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateComputePipeline) == 1);
    CHECK(rig.processor.resources.UtilityPipelines().Value()->Size() == 1);

    // 이 텍스처에 storage가 없으면 그린다.
    rig.desc.usage = graphics::TextureUsage::RenderTarget;
    const uint32 draws = rig.CountOps(RecordingDevice::Op::Draw);
    REQUIRE(rig.Generate());
    CHECK(rig.CountOps(RecordingDevice::Op::Draw) == draws + 3);
    CHECK(rig.CountOps(RecordingDevice::Op::Dispatch) == 6);

    // 놓은 텍스처의 요청은 아무것도 하지 않는다.
    REQUIRE(rig.lane.Retire(rig.handle));
    REQUIRE(rig.Generate());
    CHECK(rig.CountOps(RecordingDevice::Op::Draw) == draws + 3);
    CHECK(rig.device.ValidationErrorCount() == 0);
}

// 배열, cube, volume의 모든 층과 깊이를 만든다. 렌더 lane이 다른 스레드여도 같다.
TEST(RenderBase_RenderTargetMipsOnLaneShapes) {
    struct Row {
        graphics::TextureDimension dimension;
        bool isStorable;
        uint32 dispatches;
        uint32 draws;
    };
    // 한 변 8의 mip 1–3이다: 배열 2 × 3, cube 6 × 3, volume 깊이 4 + 2 + 1.
    const Row rows[] = {{graphics::TextureDimension::Texture2DArray, true, 3, 0},
                        {graphics::TextureDimension::Texture2DArray, false, 0, 6},
                        {graphics::TextureDimension::TextureCube, false, 0, 18},
                        {graphics::TextureDimension::Texture3D, true, 3, 0},
                        {graphics::TextureDimension::Texture3D, false, 0, 7}};
    for (const RenderLaneMode mode : {RenderLaneMode::Inline, RenderLaneMode::Thread}) {
        for (const Row& row : rows) {
            MipLaneRig rig;
            rig.desc.dimension = row.dimension;
            rig.desc.depth = row.dimension == graphics::TextureDimension::Texture3D ? 8u : 1u;
            rig.desc.arraySize =
                row.dimension == graphics::TextureDimension::Texture2DArray ? 2u : 1u;
            rig.desc.usage = row.isStorable ? graphics::TextureUsage::RenderTarget |
                                                  graphics::TextureUsage::Storage
                                            : graphics::TextureUsage::RenderTarget;
            REQUIRE(rig.Start(mode));
            const uint32 draws = rig.CountOps(RecordingDevice::Op::Draw);
            REQUIRE(rig.Generate());
            CHECK(rig.CountOps(RecordingDevice::Op::Dispatch) == row.dispatches);
            CHECK(rig.CountOps(RecordingDevice::Op::Draw) == draws + row.draws);
            CHECK(rig.device.ValidationErrorCount() == 0);
            REQUIRE(rig.lane.Retire(rig.handle));
        }
    }
}

// 만들지 못하면 같은 까닭은 한 번만 알리고, 성공한 뒤의 실패는 다시 알린다. 자원을 내놓지 않는
// 호스트는 mip이 있는 render target을 만들 때 알린다.
TEST(RenderBase_RenderTargetMipFailuresLogOnce) {
    rocks::texture_cache_test::LogErrorCapture logs("RenderBase.RenderTarget");
    REQUIRE(logs.started);
    {
        MipLaneRig rig;
        REQUIRE(rig.Start());
        const graphics::TextureUsage usage = rig.desc.usage;
        rig.desc.usage = graphics::TextureUsage::Sampled;
        REQUIRE(rig.Generate() && rig.Generate());
        CHECK(logs.Errors() == 1 && rig.CountOps(RecordingDevice::Op::Dispatch) == 0);
        rig.desc.usage = usage;
        REQUIRE(rig.Generate());
        CHECK(logs.Errors() == 1 && rig.CountOps(RecordingDevice::Op::Dispatch) == 3);
        rig.desc.usage = graphics::TextureUsage::Sampled;
        REQUIRE(rig.Generate());
        CHECK(logs.Errors() == 2);
        REQUIRE(rig.lane.Retire(rig.handle));
    }

    // 한 대상의 성공이 다른 대상의 실패를 잊게 하지 않는다.
    {
        EngineRenderResources resources(Allocator_());
        const RenderHandle first{SlotHandle{1, 1}};
        const RenderHandle second{SlotHandle{2, 1}};
        CHECK(resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, first,
                                          ErrorCode::NotFound));
        for (uint32 frame = 0; frame < 3; ++frame) {
            CHECK(!resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, second,
                                               ErrorCode::None));
            CHECK(!resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, first,
                                               ErrorCode::NotFound));
        }

        CHECK(resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, second,
                                          ErrorCode::Unsupported));
        CHECK(!resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, first,
                                           ErrorCode::NotFound) &&
              !resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, second,
                                           ErrorCode::Unsupported));
        CHECK(resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, first,
                                          ErrorCode::OutOfMemory));
        // 기억하는 수에는 끝이 있다. 밀려난 대상만 다시 알린다.
        for (uint32 index = 0; index < EngineRenderResources::UtilityFailureLimit; ++index) {
            CHECK(resources.NoteUtilityResult(EngineUtilityWork::MipGeneration,
                                              RenderHandle{SlotHandle{10 + index, 1}},
                                              ErrorCode::NotFound));
        }

        CHECK(!resources.NoteUtilityResult(EngineUtilityWork::MipGeneration,
                                           RenderHandle{SlotHandle{10, 1}}, ErrorCode::NotFound));
        CHECK(resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, first,
                                          ErrorCode::OutOfMemory));
    }

    MipLaneRig bare;
    bare.processor.offersResources = false;
    REQUIRE(bare.Start());
    CHECK(logs.Errors() == 3);
    REQUIRE(bare.Generate());
    CHECK(logs.Errors() == 3 && bare.CountOps(RecordingDevice::Op::Dispatch) == 0);
    REQUIRE(bare.lane.Retire(bare.handle));
}

namespace {

// 층 둘인 render target과 원본 텍스처 둘이 있는 lane이다.
struct TerrainTargetLaneRig {
    TerrainTargetLaneRig() noexcept {
        rig.provider.fill = &testing::FillTerrainTargetLayout;
        rig.device.KeepDrawInputs(true);
        rig.desc.mipLevels = 1;
        rig.desc.dimension = graphics::TextureDimension::Texture2DArray;
        rig.desc.arraySize = 2;
        rig.desc.format = graphics::PixelFormat::RGBA8Unorm;
        rig.desc.usage = graphics::TextureUsage::RenderTarget;
    }

    bool Start() noexcept {
        if (!rig.Start()) {
            return false;
        }

        for (RenderHandle& source : sources) {
            auto reserved = rig.lane.ReserveHandle(RenderResourceKind::Texture);
            if (!reserved) {
                return false;
            }

            source = reserved.Value();
            RenderTargetCreation creation;
            creation.handle = source;
            creation.desc = rig.desc;
            if (!rig.lane.PostResource(Move(creation), &CreateRenderTargetOnLane)) {
                return false;
            }
        }

        return rig.Finish();
    }

    // 층 1에 하나, 층 0에 둘을 그린다.
    TerrainTargetDrawing Weights() const noexcept {
        TerrainTargetDrawing drawing(Allocator_());
        drawing.target = rig.handle;
        drawing.desc = rig.desc;
        drawing.isWeight = true;
        CHECK(drawing.slices.TryPushBack(graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f}));
        CHECK(drawing.slices.TryPushBack(graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f}));
        const uint32 slices[] = {0, 0, 1};
        for (uint32 index = 0; index < 3; ++index) {
            TerrainTargetDraw draw;
            draw.slice = slices[index];
            draw.scissor = {index, 1, 2 + index, 3};
            draw.constants.axes.x = 0.5f + static_cast<float>(index);
            draw.constants.options.x = 7 + index;
            draw.sources[1] = sources[index == 1 ? 1 : 0];
            // 둘째 그리기만 텍스처 둘을 읽는다.
            draw.sources[2] = index == 1 ? sources[0] : RenderHandle{};
            CHECK(drawing.draws.TryPushBack(draw));
        }

        return drawing;
    }

    bool Post(TerrainTargetDrawing&& drawing) noexcept {
        return rig.lane.PostResource(Move(drawing), &DrawTerrainTargetOnLane).IsOk() &&
               rig.Finish();
    }

    bool Release() noexcept {
        return rig.lane.Retire(rig.handle).IsOk() && rig.lane.Retire(sources[0]).IsOk() &&
               rig.lane.Retire(sources[1]).IsOk();
    }

    MipLaneRig rig;
    RenderHandle sources[2];
};

} // namespace

// 층마다 pass 하나로 지우고, 그 층의 그리기를 제 scissor와 상수로 그린다. 파이프라인은 종류마다 한
// 번 만든다. 끝난 mip은 셰이더가 읽는 상태다.
TEST(RenderBase_TerrainTargetDrawsSlices) {
    TerrainTargetLaneRig rig;
    REQUIRE(rig.Start());
    RecordingDevice& device = rig.rig.device;
    const uint32 passes = rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    const uint32 pipelines = rig.rig.CountOps(RecordingDevice::Op::CreatePipeline);
    const uint32 transitions = rig.rig.CountOps(RecordingDevice::Op::Transition);
    REQUIRE(rig.Post(rig.Weights()));
    // 층 둘과 전이 하나다.
    CHECK(rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == passes + 3);
    CHECK(rig.rig.CountOps(RecordingDevice::Op::CreatePipeline) == pipelines + 1);
    CHECK(rig.rig.CountOps(RecordingDevice::Op::Transition) == transitions + 1);
    const Span<const RecordingDevice::DrawInput> draws = device.DrawInputs();
    REQUIRE(draws.Size() == 3);
    for (uint32 index = 0; index < 3; ++index) {
        const RecordingDevice::DrawInput& draw = draws[index];
        CHECK(draw.slice == (index == 2 ? 1u : 0u) && draw.cleared);
        CHECK(draw.clear.a == (index == 2 ? 1.0f : 0.0f));
        CHECK(draw.scissor.x == index && draw.scissor.y == 1 && draw.scissor.width == 2 + index &&
              draw.scissor.height == 3);
        REQUIRE(draw.constantBytes == sizeof(TerrainTargetConstants));
        TerrainTargetConstants constants;
        platform::MemoryCopy(&constants, draw.constants, sizeof(constants));
        CHECK(constants.axes.x == 0.5f + static_cast<float>(index) &&
              constants.options.x == 7 + index);
        CHECK(device.TextureAccess(draw.target, 0, draw.slice) ==
              graphics::ResourceAccess::SrvGraphics);
    }

    // 제 텍스처를 묶는다. 읽지 않는 칸에도 그 그리기가 읽는 것이 있다.
    const graphics::TextureHandle first = draws[0].textures[1];
    const graphics::TextureHandle second = draws[1].textures[1];
    CHECK(!first.IsNull() && !second.IsNull() && first != second);
    CHECK(draws[2].textures[1] == first && draws[1].textures[2] == first);
    CHECK(draws[0].textures[0] == first && draws[0].textures[2] == first &&
          draws[0].textures[3] == first);
    CHECK(first != draws[0].target && second != draws[0].target);

    // 높이는 다른 파이프라인이고, 그릴 것이 없는 층도 지운다.
    TerrainTargetDrawing heights = rig.Weights();
    heights.isWeight = false;
    heights.draws.Clear();
    REQUIRE(rig.Post(Move(heights)));
    CHECK(rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == passes + 6);
    CHECK(rig.rig.CountOps(RecordingDevice::Op::CreatePipeline) == pipelines + 2);
    CHECK(device.DrawInputs().Size() == 3);
    REQUIRE(rig.Post(rig.Weights()));
    CHECK(rig.rig.CountOps(RecordingDevice::Op::CreatePipeline) == pipelines + 2);
    CHECK(device.ValidationErrorCount() == 0);

    // 놓은 대상에는 아무것도 하지 않는다.
    TerrainTargetDrawing late = rig.Weights();
    REQUIRE(rig.Release());
    const uint32 before = rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    REQUIRE(rig.Post(Move(late)));
    CHECK(rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == before);
}

// 읽을 텍스처가 없으면 대상을 지우지 않고 한 번만 알린다. mip을 만드는 일의 결과와 섞이지 않는다.
TEST(RenderBase_TerrainTargetFailuresKeepTheTarget) {
    rocks::texture_cache_test::LogErrorCapture logs("RenderBase.TerrainTarget");
    REQUIRE(logs.started);
    TerrainTargetLaneRig rig;
    REQUIRE(rig.Start());
    const uint32 passes = rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    for (uint32 round = 0; round < 2; ++round) {
        // 마지막 그리기만 읽을 것이 없다.
        TerrainTargetDrawing drawing = rig.Weights();
        drawing.draws[2].sources[1] = {};
        REQUIRE(rig.Post(Move(drawing)));
        CHECK(logs.Errors() == 1);
    }

    CHECK(rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == passes);
    CHECK(rig.rig.device.DrawInputs().IsEmpty());

    // 성공한 뒤의 실패는 다시 알린다.
    REQUIRE(rig.Post(rig.Weights()));
    CHECK(rig.rig.device.DrawInputs().Size() == 3);
    TerrainTargetDrawing again = rig.Weights();
    again.draws[0].sources[1] = {};
    REQUIRE(rig.Post(Move(again)));
    CHECK(logs.Errors() == 2);
    REQUIRE(rig.Release());

    // 같은 대상의 다른 일은 따로 기억한다.
    EngineRenderResources resources(Allocator_());
    const RenderHandle target{SlotHandle{1, 1}};
    CHECK(
        resources.NoteUtilityResult(EngineUtilityWork::TerrainTarget, target, ErrorCode::NotFound));
    CHECK(!resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, target, ErrorCode::None));
    CHECK(!resources.NoteUtilityResult(EngineUtilityWork::TerrainTarget, target,
                                       ErrorCode::NotFound));
    CHECK(
        resources.NoteUtilityResult(EngineUtilityWork::MipGeneration, target, ErrorCode::NotFound));
}

// 셰이더가 없거나 읽을 텍스처를 이미 놓았으면 대상을 지우지 않는다.
TEST(RenderBase_TerrainTargetNeedsItsShaderAndSources) {
    rocks::texture_cache_test::LogErrorCapture logs("RenderBase.TerrainTarget");
    REQUIRE(logs.started);
    TerrainTargetLaneRig bare;
    // 자리 이름이 다른 셰이더다.
    bare.rig.provider.fill = &testing::FillUtilityLayout;
    REQUIRE(bare.Start());
    const uint32 passes = bare.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    REQUIRE(bare.Post(bare.Weights()));
    REQUIRE(bare.Post(bare.Weights()));
    CHECK(logs.Errors() == 1);
    CHECK(bare.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == passes);
    REQUIRE(bare.Release());

    TerrainTargetLaneRig late;
    REQUIRE(late.Start());
    const uint32 before = late.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    REQUIRE(late.rig.lane.Retire(late.sources[1]));
    REQUIRE(late.Post(late.Weights()));
    CHECK(logs.Errors() == 2);
    CHECK(late.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == before);
    REQUIRE(late.rig.lane.Retire(late.rig.handle));
    REQUIRE(late.rig.lane.Retire(late.sources[0]));
}

// 기록하다가 실패해도 대상은 셰이더가 읽는 상태다. 그 뒤의 층은 그리지 않는다.
TEST(RenderBase_TerrainTargetStaysReadableAfterAFailedDraw) {
    rocks::texture_cache_test::LogErrorCapture logs("RenderBase.TerrainTarget");
    REQUIRE(logs.started);
    TerrainTargetLaneRig rig;
    REQUIRE(rig.Start());
    RecordingDevice& device = rig.rig.device;
    const uint32 passes = rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen);
    device.SetDrawConstantFailure(1);
    REQUIRE(rig.Post(rig.Weights()));
    CHECK(logs.Errors() == 1);
    REQUIRE(device.DrawInputs().Size() == 1);
    // 층 하나와 전이 하나다.
    CHECK(rig.rig.CountOps(RecordingDevice::Op::BeginOffscreen) == passes + 2);
    const graphics::TextureHandle target = device.DrawInputs()[0].target;
    CHECK(device.TextureAccess(target, 0, 0) == graphics::ResourceAccess::SrvGraphics &&
          device.TextureAccess(target, 0, 1) == graphics::ResourceAccess::SrvGraphics);
    CHECK(device.ValidationErrorCount() == 0);
    REQUIRE(rig.Post(rig.Weights()));
    CHECK(device.DrawInputs().Size() == 4 && logs.Errors() == 1);
    REQUIRE(rig.Release());
}

// 감시 재컴파일의 교체 연결(9.8절 "SH4 연결"): revision이 오르면 프레임 경계에서 새 집합으로 바꾸고
// 옛 집합의 cache 항목을 회수하며, 진행 중 프레임의 lease가 풀릴 때까지 옛 집합을 남긴다. 공급이
// 실패한 revision은 거부하고 현재를 유지하며 다시 열지 않는다. 쿠킹 라이브러리 집합은 다시 열지
// 않는다.
TEST(RenderBase_EngineRenderResourcesSwapProviderRevisions) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    ReloadingProvider provider;
    REQUIRE(host.AttachProvider(provider));
    {
        EngineRenderResources resources(Allocator_());
        PipelineCache cache(Allocator_(), device);
        REQUIRE(resources.Open(device, host));
        CHECK(resources.ShaderRevision() == 1 && provider.requests == 1);
        // revision이 그대로면 아무 일도 하지 않는다.
        CHECK(!resources.ApplyShaderUpdates(&cache) && provider.requests == 1);

        ShaderSet* first = resources.Shaders();
        REQUIRE(first != nullptr);
        CHECK(first->PipelineLog() == &resources.PipelineLog());
        auto copy = first->FindEntry(CopyTexturePixelType.hash);
        REQUIRE(copy);
        auto request =
            FullscreenPipelineRequest(*first, copy.Value(), graphics::PixelFormat::RGBA8Unorm);
        REQUIRE(request);
        REQUIRE(cache.FindOrCreate(request.Value()));
        CHECK(cache.Size() == 1);
        // 진행 중 프레임이 옛 집합을 잡고 있다.
        REQUIRE(first->TryAcquireLease());

        // 도우미 캐시도 새 집합으로 바뀐다. 코드가 같으므로 파이프라인은 남는다.
        auto utilities = resources.UtilityPipelines();
        REQUIRE(utilities && utilities.Value()->FindOrCreate(request.Value()));
        CHECK(utilities.Value()->Size() == 1);

        provider.revision = 2;
        CHECK(resources.ApplyShaderUpdates(&cache));
        CHECK(resources.UtilityPipelines().Value() == utilities.Value() &&
              utilities.Value()->Size() == 1);
        // 남은 파이프라인은 이미 새 집합의 것이다(옛 집합을 없애도 그대로다).
        utilities.Value()->RetireSet(*first);
        CHECK(utilities.Value()->Size() == 1);
        ShaderSet* second = resources.Shaders();
        REQUIRE(second != nullptr);
        CHECK(second->PipelineLog() == &resources.PipelineLog());
        CHECK(second != first && second->Epoch() != first->Epoch());
        CHECK(second->State() == ShaderSetState::Ready);
        CHECK(first->State() == ShaderSetState::Retired && !first->TryAcquireLease());
        CHECK(cache.Size() == 1);
        CHECK(resources.ShaderRevision() == 2 && resources.ShaderSwaps() == 1 &&
              provider.requests == 2);
        // 내장 자원 팩은 새 집합의 항목을 가리킨다.
        const BuiltinShaderEntries& entries = resources.Builtins().ShaderEntries();
        CHECK(second->Entry(entries.copyPixel) != nullptr &&
              entries.copyPixel == second->FindEntry(CopyTexturePixelType.hash).Value());
        first->ReleaseLease();
        CHECK(!resources.ApplyShaderUpdates(&cache));

        // 공급 실패 revision은 거부하고 현재를 유지한다(다시 열지 않는다).
        provider.fail = true;
        provider.revision = 3;
        CHECK(!resources.ApplyShaderUpdates(&cache));
        CHECK(resources.Shaders() == second && resources.ShaderRevision() == 2 &&
              resources.ShaderRejections() == 1 && provider.requests == 3);
        CHECK(!resources.ApplyShaderUpdates(&cache) && provider.requests == 3);

        // 고친 revision은 다시 교체한다.
        provider.fail = false;
        provider.revision = 4;
        CHECK(resources.ApplyShaderUpdates(&cache));
        CHECK(resources.Shaders() != second && resources.ShaderRevision() == 4 &&
              resources.ShaderSwaps() == 2);
        cache.Clear();
        resources.Retire(device);
        CHECK(!resources.IsReady() && resources.Shaders() == nullptr);
        CHECK(resources.UtilityPipelines().Error() == ErrorCode::NotReady);
        CHECK(!resources.ApplyShaderUpdates(&cache));
    }

    // 쿠킹 라이브러리로 연 집합은 revision이 올라도 다시 열지 않는다.
    FakeCookedSource cooked(host.Registry());
    REQUIRE(host.AttachCookedLibraries(cooked));
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        REQUIRE(resources.OpenedFromCookedLibrary());
        const uint32 requests = provider.requests;
        provider.revision = 9;
        CHECK(!resources.ApplyShaderUpdates(nullptr) && provider.requests == requests);
        CHECK(resources.ShaderRevision() == 0);
        resources.Retire(device);
    }

    host.DetachCookedLibraries(cooked);
    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 컴파일러는 자원이 열려 있는 동안 하나이고 도우미 캐시도 그것을 쓴다. 닫으면 아직 시작하지 않은
// 요청은 만들지 않고, 만든 것의 합계를 적은 뒤 사라진다.
TEST(RenderBase_EngineRenderResourcesOwnTheCompiler) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    ReloadingProvider provider;
    REQUIRE(host.AttachProvider(provider));
    EngineRenderResources resources(Allocator_());
    CHECK(resources.Compiler().Error() == ErrorCode::NotReady);
    REQUIRE(resources.Open(device, host));
    auto compiler = resources.Compiler();
    auto utilities = resources.UtilityPipelines();
    REQUIRE(compiler && utilities);
    CHECK(resources.Compiler().Value() == compiler.Value());
    PipelinePrewarmSettings settings;
    settings.threads = 1;
    compiler.Value()->ApplySettings(settings);

    ShaderSet& set = *resources.Shaders();
    auto copy = set.FindEntry(CopyTexturePixelType.hash);
    REQUIRE(copy);
    auto first = FullscreenPipelineRequest(set, copy.Value(), graphics::PixelFormat::RGBA8Unorm);
    auto second = FullscreenPipelineRequest(set, copy.Value(), graphics::PixelFormat::RGBA16Float);
    REQUIRE(first && second);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    device.HoldNextPipeline(entered, open);
    const auto making = utilities.Value()->Request(first.Value(), PipelinePriority::Normal);
    REQUIRE(making);
    (void)entered.Wait();
    const auto waiting = utilities.Value()->Request(second.Value(), PipelinePriority::Required);
    CHECK(waiting && compiler.Value()->QueuedCount() == 1);
    open.Signal();
    const uint64 before = device.PipelineCreateCalls();
    resources.Retire(device);
    // 닫기 전에 작업 스레드가 둘째를 시작했을 수도 있다. 어느 쪽이든 남는 것은 없다.
    CHECK(device.PipelineCreateCalls() <= before + 1 && device.LivePipelines() == 0);
    CHECK(resources.Compiler().Error() == ErrorCode::NotReady);

    // 다시 열면 새 컴파일러다.
    REQUIRE(resources.Open(device, host));
    REQUIRE(resources.Compiler());
    CHECK(resources.Compiler().Value()->ThreadCount() == 0);
    resources.Retire(device);
    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 공급자 경로의 Project 집합(MaterialSystem 11.6절 MDS-3 세부 MRB10): Open이 엔진 집합 다음에
// Project 집합을 공급자로 열고(첫 요청 — 빈 묶음) 채택 묶음을 Provider로 게시한다. Project
// revision이 오르면 ApplyShaderUpdates가 엔진 교체 없이 Project 집합만 바꾸고(epoch 바뀜) 묶음을
// 다시 게시한다. 공급 실패 revision은 거부한다. 처음 Project 공급이 실패해도 Open은 성공하고(집합
// 없음), 다음 revision이 현재로 들어온다. Retire는 게시를 None으로 거둔다.
TEST(RenderBase_EngineRenderResourcesProvideProjectShaders) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    ReloadingProvider provider;
    REQUIRE(host.AttachProvider(provider));
    const ProjectBundlePublication& published = host.ProjectBundles();
    CHECK(published.Source() == ProjectBundleSource::None && published.Generation() == 0);
    {
        EngineRenderResources resources(Allocator_());
        PipelineCache cache(Allocator_(), device);
        REQUIRE(resources.Open(device, host));
        ShaderSet* first = resources.ProjectShaders();
        REQUIRE(first != nullptr);
        CHECK(first->PipelineLog() == &resources.PipelineLog());
        CHECK(first->EntryCount() == 0 && provider.projectRequests == 1);
        CHECK(resources.ProjectShaderRevision() == 1);
        CHECK(published.Source() == ProjectBundleSource::Provider && published.BundleCount() == 0);
        char format[shader::MaxShaderFormatIdBytes];
        published.CopyFormatId(format);
        CHECK(StringView(format) == StringView("D3D12_SM6"));
        CHECK(!resources.ApplyShaderUpdates(&cache) && provider.projectRequests == 1);

        // 묶음이 든 revision: 엔진은 그대로, Project 집합만 바뀌고 게시에 묶음이 든다.
        const uint64 generation = published.Generation();
        provider.projectBundle = ReloadingProvider::BundleId;
        provider.projectRevision = 2;
        CHECK(!resources.ApplyShaderUpdates(&cache));
        ShaderSet* second = resources.ProjectShaders();
        REQUIRE(second != nullptr);
        CHECK(second->PipelineLog() == &resources.PipelineLog());
        CHECK(second != first && second->Epoch() != first->Epoch());
        CHECK(second->ContainsBundle(ReloadingProvider::BundleId));
        CHECK(!second->ContainsBundle(ReloadingProvider::BundleId + 1));
        CHECK(resources.ProjectShaderRevision() == 2 && resources.ShaderRevision() == 1);
        CHECK(published.Generation() == generation + 1 &&
              published.Contains(ReloadingProvider::BundleId) && published.BundleCount() == 1);

        // 공급 실패 revision은 거부하고 지금 집합과 게시를 둔다.
        provider.projectFail = true;
        provider.projectRevision = 3;
        CHECK(!resources.ApplyShaderUpdates(&cache));
        CHECK(resources.ProjectShaders() == second && resources.ProjectShaderRevision() == 2);
        CHECK(published.Contains(ReloadingProvider::BundleId));
        provider.projectFail = false;
        cache.Clear();
        resources.Retire(device);
        CHECK(published.Source() == ProjectBundleSource::None && published.BundleCount() == 0);
    }

    // 처음 Project 공급이 실패해도 Open은 성공한다(집합 없음 — Error). 다음 revision이 들어온다.
    provider.projectFail = true;
    provider.projectRevision = 5;
    {
        EngineRenderResources resources(Allocator_());
        REQUIRE(resources.Open(device, host));
        CHECK(resources.ProjectShaders() == nullptr);
        CHECK(published.Source() == ProjectBundleSource::Provider && published.BundleCount() == 0);
        provider.projectFail = false;
        provider.projectRevision = 6;
        CHECK(!resources.ApplyShaderUpdates(nullptr));
        REQUIRE(resources.ProjectShaders() != nullptr);
        CHECK(resources.ProjectShaders()->ContainsBundle(ReloadingProvider::BundleId));
        CHECK(published.Contains(ReloadingProvider::BundleId));
        resources.Retire(device);
    }

    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 시작 직후 헛교체가 없다(Renderer 23.10절 RS0b6): 열기 전에 revision 0(아직 안 만듦)이고 첫
// 요청이 revision 1을 만드는 공급자로 열면, 연 집합이 revision 1로 기록되어 첫 ApplyShaderUpdates가
// 다시 열지도 교체하지도 않는다(엔진·Project 둘 다).
TEST(RenderBase_EngineRenderResourcesFirstBuildIsNotSwapped) {
    RecordingDevice device(Allocator_());
    EngineShaderHost host(Allocator_());
    REQUIRE(RegisterEngine(host.Registry()));
    REQUIRE(host.Freeze());
    ReloadingProvider provider;
    provider.revision = 0;
    provider.projectRevision = 0;
    provider.buildsOnRequest = true;
    REQUIRE(host.AttachProvider(provider));
    {
        EngineRenderResources resources(Allocator_());
        PipelineCache cache(Allocator_(), device);
        REQUIRE(resources.Open(device, host));
        CHECK(provider.revision == 1 && provider.projectRevision == 1);
        CHECK(resources.ShaderRevision() == 1 && resources.ProjectShaderRevision() == 1);
        CHECK(!resources.ApplyShaderUpdates(&cache));
        CHECK(resources.ShaderSwaps() == 0 && provider.requests == 1 &&
              provider.projectRequests == 1);
        resources.Retire(device);
    }

    host.DetachProvider(provider);
    CHECK(device.WaitIdle());
    CHECK(device.PendingRetireCount() == 0);
}

// 정적 모듈 표로 새 로더를 만드는 시험이라 Monolithic에서만 돈다(Docs/Design/ModuleLoader 3.14절).
#if ROCKS_MONOLITHIC
// 늦은 등록(9.12절 1항): Freeze한 등록부로 엔진 묶음을 다시 시작하면 RenderBase 등록이
// ScopeClosed라 그 모듈 시작이 실패하고 엔진 묶음이 되돌아간다. 다른 형식이 이미 서비스에 있으면
// Attach는 아무것도 올리지 않는다.
TEST(RenderBase_EngineShaderHostRejectsLateRegistration) {
    auto created = ModuleLoader::TryCreate(Allocator_(), GeneratedModuleTable());
    REQUIRE(created);
    UniquePtr<ModuleLoader> modules = Move(created.Value());
    {
        shader::ShaderTypeRegistry foreign(Allocator_());
        REQUIRE(modules->Services().Register(foreign));
        EngineShaderHost host(Allocator_());
        CHECK(host.Attach(modules->Services()).Error() == ErrorCode::AlreadyRegistered);
        CHECK(!host.IsAttached() && modules->Services().Find<EngineShaderHost>() == nullptr);
        CHECK(modules->Services().Unregister(foreign));
    }

    EngineShaderHost host(Allocator_());
    REQUIRE(host.Attach(modules->Services()));
    REQUIRE(modules->StartEngineGroup().IsOk());
    CHECK(modules->IsStarted("RenderBase"));
    CHECK(host.Registry().Find(FullscreenTriangleVertexType.hash) != nullptr);
    REQUIRE(host.Freeze());
    modules->ShutdownEngineGroup();
    CHECK(host.Registry().Types().Size() == 0);

    const ModuleLoadReport restarted = modules->StartEngineGroup();
    CHECK(!restarted.IsOk());
    CHECK(StringView(restarted.failed) == StringView("RenderBase"));
    CHECK(modules->EngineGroupUsers() == 0 && !modules->IsStarted("RenderBase"));
    CHECK(host.Registry().Types().Size() == 0);
    modules->ShutdownGroup(ModuleGroup::Process);
    host.Detach(modules->Services());
}
#endif // ROCKS_MONOLITHIC

// 준비 진행 받는 곳(9.12절 6항): 건 동안만 보고가 가고, 0 job은 넘기지 않으며, 뗀 뒤에는 오지
// 않는다.
struct PreparationTotals {
    uint64 added = 0;
    uint64 finished = 0;

    static void Added(void* context, uint64 jobs) noexcept {
        static_cast<PreparationTotals*>(context)->added += jobs;
    }

    static void Finished(void* context, uint64 jobs) noexcept {
        static_cast<PreparationTotals*>(context)->finished += jobs;
    }
};

TEST(RenderBase_EngineShaderHostReportsPreparationProgress) {
    EngineShaderHost host(Allocator_());
    PreparationTotals totals;
    host.ReportPreparationAdded(3);
    host.SetPreparationProgress({&PreparationTotals::Added, &PreparationTotals::Finished, &totals});
    const EngineShaderHost& provider = host;
    provider.ReportPreparationAdded(5);
    provider.ReportPreparationAdded(0);
    provider.ReportPreparationFinished(2);
    provider.ReportPreparationFinished(3);
    CHECK(totals.added == 5 && totals.finished == 5);
    host.SetPreparationProgress({});
    provider.ReportPreparationAdded(7);
    provider.ReportPreparationFinished(7);
    CHECK(totals.added == 5 && totals.finished == 5);
}

} // namespace engine_shader_host_tests_file
