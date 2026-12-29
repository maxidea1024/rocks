#pragma once

#include "SandboxShaders.h"

#include <Core/Containers/Span.h>
#include <Graphics/Device.h>

namespace sandbox {

// 장치의 마지막 오류 문장을 stdout에 쓴다.
void PrintLastError(rocks::graphics::Device& device) noexcept;

// 텍스처를 셰이더로 읽어 값을 확인하는 도구다. 대상은 columns × 1 RGBA8이고, 정점 버퍼 없이 화면을
// 덮는 삼각형 하나를 그린다. 픽셀 셰이더(Texture.rsf)는 대상의 열(x)로 읽을 자리를 고른다.
//
//   TextureBench bench;
//   if (bench.Initialize(device, mips, shaders::TextureLoadMipPS, "Source") &&
//   bench.Render(texture)) {
//       const uint8* texel = bench.Pixel(mip);
//   }
//   bench.Release();
//
// 장치를 가진 스레드에서만 부른다. Release를 부르지 않으면 장치 자원이 남는다.
struct TextureBench {
    // 대상의 최대 폭이다.
    static constexpr rocks::uint32 MaxColumns = 64;

    // texture는 셰이더의 텍스처 이름이다. 실패하면 까닭을 stdout에 쓰고 거짓이다.
    bool Initialize(rocks::graphics::Device& owner, rocks::uint32 width,
                    const shaders::ShaderTypeDesc& pixel, const char* texture) noexcept;

    // texture를 묶어 그려 제출한다. 끝나기를 기다리지 않는다. before는 그리기 전에 낼 전이다.
    bool Submit(rocks::graphics::TextureHandle texture,
                rocks::Span<const rocks::graphics::ResourceTransition> before = {}) noexcept;

    // 그린 뒤 대상 전체를 pixels에 읽는다.
    bool Render(rocks::graphics::TextureHandle texture,
                rocks::Span<const rocks::graphics::ResourceTransition> before = {}) noexcept;

    // 그리지 않고 전이만 제출한다. 다음 업로드 기록은 여기서 남긴 상태에서 시작한다.
    bool SubmitTransition(const rocks::graphics::ResourceTransition& transition) noexcept;

    // 마지막 Render가 읽은 열 하나의 RGBA다.
    const rocks::uint8* Pixel(rocks::uint32 column) const noexcept {
        return pixels + column * 4;
    }

    void Release() noexcept;

    rocks::graphics::Device* device = nullptr;
    rocks::graphics::TextureHandle target;
    rocks::graphics::PipelineHandle pipeline;
    // 픽셀 셰이더의 텍스처 slot이다(값 1의 위치).
    rocks::uint32 slot = rocks::graphics::MaxResourceSlots;
    rocks::uint32 columns = 0;
    rocks::uint8 pixels[MaxColumns * 4] = {};
};

} // namespace sandbox
