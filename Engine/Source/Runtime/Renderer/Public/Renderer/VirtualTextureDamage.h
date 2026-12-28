#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// 장면이 바뀌어 다시 그려야 하는 런타임 가상 텍스처의 범위다(Docs/Design/VirtualTexture 8.3절).
// 장면을 적용할 때 세계 상자로 모으고, 그 장면을 그릴 때 RuntimeVirtualTextures::Invalidate에 준
// 뒤 부른 쪽이 비운다. 장면을 그리지 않는 프레임이 이어져도 가상 텍스처 하나가 갖는 상자의 수는
// 정해져 있다.
//
// 사용 예:
//   damage.Add(textures, oldBox, false);
//   damage.Add(textures, newBox, false);
//   runtimeTextures.Invalidate(scene, damage, gpu, frame);
//   damage.Clear();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTextureDamage {
public:
    // 가상 텍스처와 우선순위마다 갖는 상자 수의 상한이다. 넘으면 합쳐서 가장 적게 커지는 둘을
    // 합친다.
    static constexpr uint32 MaxBoxes = 16;

    // 다시 그릴 세계 상자다.
    struct Area {
        Box<double> box;
        // 페이지마다 그 페이지 폭(테두리 포함)의 이 비율만큼 상자를 더 넓힌다. 거친 페이지일수록
        // 거친 LOD로 그리는 지형은 한 점을 고쳐도 더 멀리까지 바뀐다.
        float pageMargin = 0.0f;

        bool Contains(const Area& other) const noexcept {
            return box.Contains(other.box) && pageMargin >= other.pageMargin;
        }
    };

    struct Texture {
        RenderVirtualTextureId texture;
        // [0]은 보통, [1]은 먼저 그릴 것이다. 둘을 합치지 않아 넓은 보통 범위가 먼저 그릴 것이 되지
        // 않는다.
        Area areas[2][MaxBoxes];
        uint32 counts[2]{};
        // 참이면 그 우선순위로 모두 다시 그린다. 상자는 없다.
        bool all[2]{};

        Span<const Area> Areas(bool high) const noexcept {
            return Span<const Area>(areas[high ? 1 : 0], counts[high ? 1 : 0]);
        }
    };

    explicit VirtualTextureDamage(Allocator& allocator) noexcept;

    VirtualTextureDamage(const VirtualTextureDamage&) = delete;
    VirtualTextureDamage& operator=(const VirtualTextureDamage&) = delete;

    // textures마다 world 상자를 더한다. 비었거나 유한하지 않은 상자는 버린다. 목록을 늘리지 못하면
    // 범위를 잃지 않도록 IsEverything이 참이 된다. pageMargin은 Area의 것이고 0 이상이다.
    void Add(Span<const RenderVirtualTextureId> textures, const Box<double>& world, bool high,
             float pageMargin = 0.0f) noexcept;

    // texture를 모두 다시 그린다.
    void AddAll(RenderVirtualTextureId texture, bool high) noexcept;

    // 참이면 이 장면의 모든 가상 텍스처를 모두 다시 그려야 한다.
    bool IsEverything() const noexcept {
        return everything_;
    }

    bool IsEmpty() const noexcept {
        return textures_.IsEmpty() && !everything_;
    }

    Span<const Texture> Textures() const noexcept {
        return textures_.View();
    }

    void Clear() noexcept;

private:
    // 없으면 만든다. 만들지 못하면 everything_을 켜고 nullptr다.
    Texture* FindOrAdd(RenderVirtualTextureId texture) noexcept;

    Array<Texture> textures_;
    bool everything_ = false;
};

} // namespace rocks::render
