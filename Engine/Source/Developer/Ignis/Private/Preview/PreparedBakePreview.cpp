#include "PreparedBakePreview.h"

#include "../IgnisAllocator.h"

#include <Platform/PlatformMath.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::bake_preview {

namespace PreparedBakePreview_cpp {

namespace {

// 밝기 1의 초록이다(UE GPU Lightmass의 진행 막대). 색은 √UVW와 LogL, 방향은 상수 항뿐이다.
void SetBarTexel(LightmapPreviewDesc& desc) noexcept {
    desc.barTexel[0][1] = Float16::FromFloat(1.0f);
    desc.barTexel[0][3] =
        Float16::FromFloat(platform::PlatformMath::Log2(1.0f + LightmapHqLogBlackPoint));
    desc.barTexel[1][3] = Float16::FromFloat(0.5f);
}

Result<void> Prepare(const BakeExtractResult& extracted, uint64 maximumBytes,
                     const CancelToken& cancel, PreparedBakePreview& out) noexcept {
    LightmapPreviewDesc desc(detail::IgnisAllocator());
    if (auto laidOut = LayOutBakePreview(extracted, desc, out.layout); !laidOut) {
        return laidOut;
    }

    SetBarTexel(desc);
    desc.maximumBytes = maximumBytes;
    desc.cancel = cancel;
    auto created = LightmapPreview::Create(detail::IgnisAllocator(), Move(desc));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    out.preview = Move(created.Value());
    return Result<void>::Success();
}

} // namespace

} // namespace PreparedBakePreview_cpp

void PrepareBakePreview(const BakeExtractResult& extracted, uint64 maximumBytes,
                        const CancelToken& cancel, PreparedBakePreview& out) noexcept {
    out = PreparedBakePreview();
    if (auto prepared = PreparedBakePreview_cpp::Prepare(extracted, maximumBytes, cancel, out);
        !prepared) {
        out = PreparedBakePreview();
        out.error = prepared.Error();
    }
}

} // namespace rocks::bake_preview
