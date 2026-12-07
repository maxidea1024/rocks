#include <Graphics/GraphicsBackendRegistry.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::graphics::GraphicsBackendRegistry)

namespace rocks::graphics {

StringView BackendModuleName(Backend backend) noexcept {
    switch (backend) {
    case Backend::D3D12:
        return "D3D12Graphics";
    case Backend::D3D11:
        return "D3D11Graphics";
    case Backend::OpenGL:
        return "OpenGLGraphics";
    case Backend::Vulkan:
        return "VulkanGraphics";
    case Backend::Metal:
        return "MetalGraphics";
    }

    return {};
}

} // namespace rocks::graphics
