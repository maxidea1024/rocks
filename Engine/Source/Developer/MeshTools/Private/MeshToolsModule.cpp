#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

constexpr LogCategory LogMeshTools{"MeshTools"};

// MeshTools 모듈의 수명 객체다(Docs/Design/MeshEditor 10.14절 1): 메시 파일 읽기 목록을 호스트
// 서비스로 올린다. 임포터 플러그인은 이 모듈에 의존하므로 뒤에 시작하고 먼저 내려간다.
class MeshToolsModule final : public ModuleImplementation {
public:
    MeshToolsModule() noexcept : readers_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto registered = context.Services().Register(readers_); !registered) {
            Log::Error(LogMeshTools,
                       "The mesh file readers could not be offered as a host service ({Error})",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        services_ = &context.Services();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        (void)services_->Unregister(readers_);
        services_ = nullptr;
    }

private:
    SystemAllocator allocator_;
    MeshFileReaderRegistry readers_;
    // 목록을 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
};

} // namespace

} // namespace rocks

// MeshTools 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::MeshToolsModule, MeshTools)
