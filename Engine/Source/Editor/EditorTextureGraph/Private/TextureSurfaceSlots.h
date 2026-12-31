#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphOutput.h>

namespace rocks::editor {

// 3D 미리보기의 표면이 받는 값이다.
enum class TextureSurfaceSlot : uint8 {
    BaseColor,
    Normal,
    Roughness,
    Metallic,
    AmbientOcclusion,
    EmissiveColor
};

inline constexpr usize TextureSurfaceSlotCount = 6;

// 자리 하나에 넣을 출력이다.
struct TextureSurfaceSource {
    static constexpr usize NoOutput = ~usize{0};

    // outputs의 자리다. 없으면 NoOutput이다.
    usize output = NoOutput;
    // 값 하나인 자리가 읽는 채널이다(0 빨강–2 파랑). 색과 노멀은 쓰지 않는다.
    uint8 channel = 0;

    bool IsSet() const noexcept {
        return output != NoOutput;
    }
};

struct TextureSurfaceSources {
    TextureSurfaceSource slots[TextureSurfaceSlotCount];

    TextureSurfaceSource& operator[](TextureSurfaceSlot slot) noexcept {
        return slots[static_cast<usize>(slot)];
    }

    const TextureSurfaceSource& operator[](TextureSurfaceSlot slot) const noexcept {
        return slots[static_cast<usize>(slot)];
    }
};

// 출력의 이름과 쓰임으로 자리를 고른다(Docs/Design/TextureGraph.ko.md 7.3절). 이름은 대소문자와
// 밑줄을 가리지 않는다: BaseColor·Albedo·Diffuse, Normal, Roughness, Metallic, AO·Occlusion,
// Emissive, 한 장에 담은 ORM(빨강 AO, 초록 거칠기, 파랑 금속)과 RMA. 색으로 고른 것이 없으면 남은
// 첫 출력이 색이다. 한 자리에 둘이 맞으면 앞의 것이다. 오류: 할당 실패.
//
// 사용 예:
//   auto sources = FindTextureSurfaceSources(allocator, outputs.View());
Result<TextureSurfaceSources>
FindTextureSurfaceSources(Allocator& allocator,
                          Span<const texturegraph::TextureGraphOutput> outputs) noexcept;

} // namespace rocks::editor
