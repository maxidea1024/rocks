#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks {

class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

// 그래픽 backend 선택 인자다(`--graphics=D3D11` 등 — BackendName 철자, Docs/Design/RocksStrata
// 16.12절).
inline constexpr StringView StrataGraphicsArgument = "--graphics=";

// arguments의 `--graphics=<이름>` 값이다. 없으면 플랫폼 기본(Windows D3D12, macOS Metal, 그 밖
// Vulkan)이다. 모르는 이름은 Error 로그와 InvalidArgument다.
Result<graphics::Backend> SelectStrataGraphicsBackend(Span<const StringView> arguments) noexcept;

// 그래픽 backend 등록부를 호스트 서비스로 건다(16.12절). backend 모듈은 이 객체가 사는 동안
// 싣는다. 창을 띄우는 실행과 장면을 그리는 명령(55.3절)이 쓴다.
//
// 사용 예:
//   StrataGraphicsBackends backends(modules);
//   if (!backends.IsRegistered()) { return GraphicsBackendFailed; }
//   LoadStrataGraphicsBackend(modules, backend, backends.Registry());
class StrataGraphicsBackends {
public:
    // 걸지 못하면 Error 로그를 남기고 IsRegistered가 거짓이다.
    explicit StrataGraphicsBackends(ModuleLoader& modules) noexcept;
    ~StrataGraphicsBackends() noexcept;

    StrataGraphicsBackends(const StrataGraphicsBackends&) = delete;
    StrataGraphicsBackends& operator=(const StrataGraphicsBackends&) = delete;

    bool IsRegistered() const noexcept {
        return isRegistered_;
    }

    // 등록부다. backend 모듈의 Shutdown이 프로세스 끝의 로더 종료에서도 닿으므로 프로세스가 끝날
    // 때까지 산다.
    graphics::GraphicsBackendRegistry& Registry() noexcept;

private:
    ModuleLoader& modules_;
    bool isRegistered_ = false;
};

} // namespace rocks::editor
