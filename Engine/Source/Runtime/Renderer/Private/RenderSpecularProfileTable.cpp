#include <Renderer/RenderSpecularProfileTable.h>

namespace rocks::render {

Result<void> RenderSpecularProfileTraits::MakeDefault(RenderSpecularProfileRow& out) noexcept {
    // 표본의 기본값이 흰색이다.
    return out.curves.TryResize(RenderSpecularProfileSamples);
}

Result<void> RenderSpecularProfileTraits::Fill(const RenderSpecularProfileDesc& desc,
                                               RenderSpecularProfileRow& out) noexcept {
    out.curves.Clear();
    if (auto copied = out.curves.TryAppend(desc.curves); !copied) {
        return copied;
    }

    out.texture = desc.texture;
    out.halfVector = desc.halfVector;
    return Result<void>::Success();
}

} // namespace rocks::render
