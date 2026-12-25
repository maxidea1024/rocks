#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderData/PostSettings.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/TemporalUpscalerSelection.h>

namespace rocks::render {

// 외부 업스케일러 어댑터 하나를 만드는 함수다(플러그인이 준다). allocator는 렌더러의 것이고
// 어댑터가 자기 할당에 쓴다. device는 렌더러 장치이고 어댑터가 SDK를 열 때 쓴다(어댑터보다 오래
// 산다 — 렌더러가 Close에서 ReleaseAll을 부른 뒤 어댑터를 놓고, ReleaseAll은 SDK 자원을 놓기 전에
// 장치 idle을 스스로 기다린다). SDK를 쓸 수 없는 장치여도 어댑터를 내고 caps
// supported 거짓으로 알린다(실패는 만들 수 없을 때만 — 50.7절 개정 510).
using TemporalUpscalerFactory = Result<UniquePtr<TemporalUpscalerAdapter>> (*)(
    Allocator& allocator, graphics::Device& device) noexcept;

// 호스트가 HostServices에 올리는 외부 업스케일러 공장 등록부다(Docs/Design/Renderer 50.7절 UP3c —
// UE ITemporalUpscaler를 내는 plugin 자리, GraphicsBackendRegistry와 같은 꼴). SDK를 링크하는
// 플러그인 모듈(NvidiaDlssUpscaler 등)의 Startup이 자기 방식 칸에 공장을 넣고 Shutdown이 뺀다.
// 렌더러는 RendererGpuDesc::temporalUpscalers로 받아 RendererLaneScenes::Open이 FSR 뒤 칸마다
// 어댑터를 만든다. 엔진이 싣는 방식(Builtin·Fsr·SuperResolution)은 받지 않는다. 등록·조회는 로더
// 스레드, 읽기는 그 뒤 렌더 lane이 Open에서 한다(동시에 바꾸지 않는다 — HostServices 계약).
//
// 사용 예:
//   // 호스트:
//   TemporalUpscalerRegistry upscalers;
//   (void)loader.Services().Register(upscalers);
//   gpuDesc.temporalUpscalers = &upscalers;
//   // 플러그인 Startup:
//   if (auto* upscalers = context.Services().Find<TemporalUpscalerRegistry>()) {
//       claimed_ = upscalers->Claim(TemporalUpscalerMethod::Dlss, &CreateDlssUpscaler);
//   }
class TemporalUpscalerRegistry final {
public:
    // method 칸이 비어 있으면 factory를 넣고 참이다(같은 factory면 참). 엔진 방식·범위 밖·null
    // factory이거나 다른 factory가 있으면 거짓이고 그대로 둔다.
    bool Claim(TemporalUpscalerMethod method, TemporalUpscalerFactory factory) noexcept {
        const uint32 index = static_cast<uint32>(method);
        if (!External(method) || factory == nullptr) {
            return false;
        }

        if (factories_[index] != nullptr && factories_[index] != factory) {
            return false;
        }

        factories_[index] = factory;
        return true;
    }

    // method 칸이 factory이면 비운다(모듈 Shutdown — 자기 것만 뺀다).
    void Release(TemporalUpscalerMethod method, TemporalUpscalerFactory factory) noexcept {
        const uint32 index = static_cast<uint32>(method);
        if (External(method) && factories_[index] == factory) {
            factories_[index] = nullptr;
        }
    }

    // method의 공장이다(없으면 nullptr — 플러그인이 없거나 엔진 방식).
    TemporalUpscalerFactory Factory(TemporalUpscalerMethod method) const noexcept {
        return External(method) ? factories_[static_cast<uint32>(method)] : nullptr;
    }

private:
    // 플러그인이 낼 수 있는 방식이다(Builtin은 내장 TAA, Fsr·SuperResolution은 엔진이 싣는다).
    static bool External(TemporalUpscalerMethod method) noexcept {
        const uint32 index = static_cast<uint32>(method);
        return index < TemporalUpscalerMethodCount && method != TemporalUpscalerMethod::Builtin &&
               method != TemporalUpscalerMethod::Fsr &&
               method != TemporalUpscalerMethod::SuperResolution;
    }

    TemporalUpscalerFactory factories_[TemporalUpscalerMethodCount] = {};
};

} // namespace rocks::render

ROCKS_DECLARE_HOST_SERVICE(rocks::render::TemporalUpscalerRegistry, ROCKS_RENDERER_API)
