#pragma once

#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>

// 셰이더가 읽는데 묶이지 않은 텍스처 자리가 대신 읽는 1×1 텍스처다(Docs/Design/RenderBase 9.13절
// 2항). 셰이더가 선언한 모양과 값의 종류마다 하나이고, 장치가 만들 때 함께 만들어 끝까지 쓴다.
// float는 흰색이고 정수는 0이다.
namespace rocks::graphics {

// 모양 다섯(2D, 2D 배열, 3D, cube, cube 배열)과 값의 종류 셋(float, uint, int)이다.
inline constexpr uint32 SubstituteTextureCount = 15;
// 대신할 것이 없는 자리(여러 표본, 1D, uint64)다.
inline constexpr uint32 NoSubstituteTexture = SubstituteTextureCount;

// 그 자리가 읽을 대체 텍스처의 번호다. 없으면 NoSubstituteTexture다.
ROCKS_GRAPHICS_API uint32 SubstituteTextureIndex(shader::ShaderResourceShape shape,
                                                 shader::ShaderComponentType component) noexcept;

// 장치 하나의 대체 텍스처다. 장치의 잠금이 지킨다.
//
// 사용 예:
//   auto created = substitutes_.Create(*this);              // 장치를 만든 끝에
//   const TextureHandle texture = substitutes_.Find(binding); // 묶인 텍스처가 없을 때
class ROCKS_GRAPHICS_API SubstituteTextures {
public:
    // 모두 만든다. cube 배열은 장치가 받을 때만 만든다. 실패하면 장치의 오류를 그대로 돌려주고,
    // 이미 만든 것은 장치가 사라질 때 함께 사라진다.
    Result<void> Create(Device& device) noexcept;

    // 텍스처 자리 binding을 대신할 텍스처다. 없으면 빈 handle이다.
    TextureHandle Find(const PipelineSlotBinding& binding) const noexcept {
        return Find(binding.shape, binding.component);
    }

    TextureHandle Find(shader::ShaderResourceShape shape,
                       shader::ShaderComponentType component) const noexcept {
        const uint32 index = SubstituteTextureIndex(shape, component);
        return index != NoSubstituteTexture ? textures_[index] : TextureHandle{};
    }

    // 짝 텍스처가 묶이지 않은 샘플러가 따르는 텍스처다(샘플러는 모두 같다).
    TextureHandle ForSampler() const noexcept {
        return textures_[0];
    }

    // 쓰는 쪽이 없앨 수 없는 텍스처인지다.
    bool Contains(TextureHandle texture) const noexcept;

private:
    TextureHandle textures_[SubstituteTextureCount] = {};
};

} // namespace rocks::graphics
