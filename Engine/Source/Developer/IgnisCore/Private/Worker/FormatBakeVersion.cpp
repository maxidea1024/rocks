#include <IgnisCore/Worker/FormatBakeVersion.h>

#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Lightmap/BakePostProcessVersion.h>

namespace rocks::ignis {

Result<String> FormatBakeVersion(Allocator& allocator, BakeBackendKind backend,
                                 uint32 backendVersion, StringView denoiser) noexcept {
    return TryFormat(allocator, "{} {}, post {}, {}",
                     backend == BakeBackendKind::Gpu ? "gpu" : "cpu", backendVersion,
                     BakePostProcessVersion, denoiser);
}

} // namespace rocks::ignis
