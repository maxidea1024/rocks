#include <DevelopmentShaderProvider/DevelopmentShaderProvider.h>

#include <AssetNugget/SharedShaderNuggets.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigSnapshot.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/BinnedAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Engine/PendingWorkRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::shader {

namespace {

constexpr LogCategory LogDevelopmentShaderProviderModule{"DevelopmentShaderProvider"};

// 감시 재컴파일·디버그 심볼 설정이다(Docs/Design/ShaderSystem 16.3절 SSD75). 켜고 끄면 감시
// 스레드가 생기거나 모든 셰이더 키가 바뀌므로 부팅 값이다.
constinit BootCVar<bool> RecompileOnSaveVar =
    cvar::Boot("shader.recompile_on_save", true)
        .Help("Watches the shader source folders and recompiles the shaders that depend on a "
              "saved file (development executables only). Fixed after startup.");

constinit BootCVar<bool> ShaderSymbolsVar =
    cvar::Boot("shader.symbols", false)
        .Help("Compiles shaders with debug symbols and writes the symbol files to "
              "Saved/ShaderSymbols/<format> (PDB for D3D, a SPIR-V module with debug lines for "
              "Vulkan). Fixed after startup.");

// DevelopmentShaderProvider 모듈의 수명 객체다(Docs/Design/RenderBase 9.12절 4항,
// Docs/Design/ModuleLoader 3.12절). 호스트가 엔진 셰이더 호스트를 서비스로 올렸으면 공급자를 만들어
// 붙이고, Shutdown에서 떼고 감시·워커를 멈춘다. 서비스가 없으면(셰이더를 쓰지 않는 호스트·도구)
// 아무 일도 하지 않는다. 호스트가 이미 다른 공급자를 붙였으면 그것을 존중한다(Info만 남긴다).
// 엔진 대기 작업 등록소 서비스가 있으면(엔진 묶음의 Engine 모듈 — 진행 보고 8장 개정 8) 공급자의
// 대기 작업 "Shaders"를 등록하고 Shutdown에서 뗀다(등록소는 이 모듈보다 오래 산다).
// 공급자 할당자가 작은 블록용으로 예약하는 주소 범위다(도구처럼 작게 — BinnedAllocator 기본 예약은
// 프로세스 범용 할당자 크기다).
constexpr usize ProviderAllocatorReserveBytes = usize{256} << 20;

BinnedAllocatorConfig ProviderAllocatorConfig() noexcept {
    BinnedAllocatorConfig config;
    config.reserveBytes = ProviderAllocatorReserveBytes;
    return config;
}

class DevelopmentShaderProviderModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.Register(RecompileOnSaveVar, ShaderSymbolsVar);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        render::EngineShaderHost* host = context.Services().Find<render::EngineShaderHost>();
        if (host == nullptr) {
            return Result<void>::Success();
        }

        if (host->Provider() != nullptr) {
            Log::Info(LogDevelopmentShaderProviderModule,
                      "A shader provider is already attached; the development shader provider "
                      "stays idle");
            return Result<void>::Success();
        }

        ReadSharedShaderFolder();

        // CVar는 설정 문맥이 묶인 스레드에서만 읽는다. 설정 문맥 없이 엔진 묶음을 시작하는
        // 호스트(Sandbox self-test)는 기본값이다.
        DevelopmentShaderProviderOptions options;
        if (config::detail::CurrentBinding().snapshot != nullptr) {
            options.watchSources = RecompileOnSaveVar.Get();
            options.debugSymbols = ShaderSymbolsVar.Get();
        }
        auto created = DevelopmentShaderProvider::TryCreate(allocator_, *host, options);
        if (!created) {
            Log::Error(LogDevelopmentShaderProviderModule,
                       "The development shader provider could not be created: {Error}",
                       ErrorCodeName(created.Error()));
            return Result<void>::Failure(created.Error());
        }

        if (auto attached = host->AttachProvider(*created.Value()); !attached) {
            return attached;
        }

        provider_ = Move(created.Value());
        host_ = host;
        services_ = &context.Services();
        if (PendingWorkRegistry* registry = services_->Find<PendingWorkRegistry>()) {
            if (auto registered = registry->Register(provider_->PendingWork()); registered) {
                registry_ = registry;
            } else {
                Log::Warning(LogDevelopmentShaderProviderModule,
                             "Shader compiling is not reported as pending work: {Error}",
                             ErrorCodeName(registered.Error()));
            }
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (host_ == nullptr) {
            return;
        }

        // 등록을 먼저 뗀다(RemainingCount가 다른 스레드에서 불린다 — 공급자 Shutdown 전에).
        // 서비스가 사라졌거나 바뀌었으면 그 등록소는 이미 없다(같은 로더의 Engine 둘 — 진행 보고
        // 15장 11).
        if (registry_ != nullptr && services_->Find<PendingWorkRegistry>() == registry_) {
            (void)registry_->Unregister(provider_->PendingWork());
        }

        registry_ = nullptr;

        host_->DetachProvider(*provider_);
        provider_->Shutdown();
        provider_.Reset();
        host_ = nullptr;
    }

private:
    // 여러 worktree가 함께 쓰는 셰이더 폴더를 환경 변수에서
    // 받는다(Docs/Design/AssetSystem 9.2.2절). 잘못된 값이면 공유하지 않고 계속한다.
    void ReadSharedShaderFolder() noexcept {
        String value(allocator_);
        if (auto applied = ApplySharedShaderNuggetVariable(value); !applied) {
            Log::Error(LogDevelopmentShaderProviderModule,
                       "The environment variable {Variable} was rejected: '{Value}' must be an "
                       "absolute folder path ({Error}); compiled shaders are not shared",
                       StringView(SharedShaderNuggetVariable), value.View(),
                       ErrorCodeName(applied.Error()));
        }
    }

    // 큰 할당의 상위 할당자다.
    SystemAllocator backing_;
    // 공급자·워커·너겟 캐시 저장소다. 여러 스레드가 동시에 작은 할당을 많이 하므로(병렬 전처리 —
    // ShaderSystem 16.6절 SSD99) 스레드 캐시가 있는 BinnedAllocator다.
    BinnedAllocator allocator_{backing_, ProviderAllocatorConfig()};
    render::EngineShaderHost* host_ = nullptr;
    // 대기 작업을 등록한 엔진 등록소와 그것을 찾은 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
    PendingWorkRegistry* registry_ = nullptr;
    UniquePtr<DevelopmentShaderProvider> provider_;
};

} // namespace

} // namespace rocks::shader

ROCKS_IMPLEMENT_MODULE(rocks::shader::DevelopmentShaderProviderModule, DevelopmentShaderProvider)
