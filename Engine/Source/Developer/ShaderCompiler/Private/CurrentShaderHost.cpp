#include <Core/Text/StringView.h>
#include <HostConfig/HostSettings.h>
#include <ShaderCompiler/CurrentShaderHost.h>

namespace rocks::shader {

ShaderHost CurrentShaderHost() noexcept {
    return HostPlatformName() == StringView("Mac") ? ShaderHost::MacosArm64
                                                   : ShaderHost::WindowsX64;
}

} // namespace rocks::shader
