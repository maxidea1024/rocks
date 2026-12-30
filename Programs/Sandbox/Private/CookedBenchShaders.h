#pragma once

#include "CookedSelfTestShaders.h"

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/EngineShaderHost.h>
#include <stdio.h>

namespace sandbox {

// 장면 색을 그려 보는 GPU 시험이 쓰는 셰이더다. 장면 색은 base pass가 만들고 base pass는 Project
// 셰이더 집합이 있어야 돌므로, 시험 콘텐츠 쿠킹의 엔진 집합과 Project 집합을 함께 연다.
//
// 사용 예:
//   CookedBenchShaders cooked(allocator, device);
//   switch (cooked.Open("D3D12 Radia scene")) { ... Ready일 때만 Engine()·Project()·Host()를 쓴다 }
//
// 수명: 연 집합은 이 객체가 파괴될 때 놓는다. 집합을 쓰는 객체를 먼저 닫는다.
class CookedBenchShaders {
public:
    enum class State : rocks::uint8 {
        Ready,
        // 쿠킹이 없거나 이 backend의 형식이 없다. 까닭은 출력했다.
        NotRun,
        // 쿠킹은 있는데 열지 못했다. [FAIL]을 출력했다.
        Failed,
    };

    CookedBenchShaders(rocks::Allocator& allocator, rocks::graphics::Device& device) noexcept
        : cooked_(CookedSelfTestShaders::TestContent()), device_(device), resources_(allocator) {
    }

    ~CookedBenchShaders() noexcept {
        resources_.Retire(device_);
    }

    CookedBenchShaders(const CookedBenchShaders&) = delete;
    CookedBenchShaders& operator=(const CookedBenchShaders&) = delete;

    State Open(const char* name) noexcept {
        if (!cooked_.IsReady()) {
            printf("  [NOT RUN] %s images: %s\n", name, cooked_.Reason());
            return State::NotRun;
        }

        if (!cooked_.Cooks(device_.Info().backend)) {
            printf("  [NOT RUN] %s images: the cook has no shader format for this backend\n", name);
            return State::NotRun;
        }

        if (!resources_.Open(device_, cooked_.Host()) || resources_.Shaders() == nullptr ||
            resources_.ProjectShaders() == nullptr) {
            printf("  [FAIL] %s images: the test content cook opens its shader sets\n", name);
            return State::Failed;
        }

        return State::Ready;
    }

    rocks::render::ShaderSet& Engine() noexcept {
        return *resources_.Shaders();
    }

    rocks::render::ShaderSet* Project() noexcept {
        return resources_.ProjectShaders();
    }

    const rocks::render::EngineShaderHost& Host() const noexcept {
        return cooked_.Host();
    }

private:
    CookedSelfTestShaders& cooked_;
    rocks::graphics::Device& device_;
    rocks::render::EngineRenderResources resources_;
};

} // namespace sandbox
