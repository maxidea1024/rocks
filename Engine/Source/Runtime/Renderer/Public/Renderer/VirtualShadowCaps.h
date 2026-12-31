#pragma once

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

// 장치가 가상 그림자를 그릴 수 있는가다(Docs/Design/VirtualShadows 1.2절).
struct VirtualShadowCaps {
    // Polyte를 그릴 수 있고, 대상이 없는 pass가 가장 큰 창(4096)까지 된다.
    bool supported = false;

    bool operator==(const VirtualShadowCaps&) const noexcept = default;
};

// 장치의 능력을 본다. 어느 스레드에서 불러도 된다.
ROCKS_RENDERER_API VirtualShadowCaps VirtualShadowCapsOf(const graphics::Device& device) noexcept;

} // namespace rocks::render
