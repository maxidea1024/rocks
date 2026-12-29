#include "MaterialTextureUsers.h"

#include <MaterialSchema/MaterialArtifact.h>

#include "MaterialArtifactTraits.h"
#include "MaterialSlotTexture.h"

namespace rocks {

namespace {

// 가상 텍스처에 그리는 출력이 있는가다. 가상 텍스처의 페이지는 스트리밍으로 mip이 더 올라와도 다시
// 그리지 않으므로, 모든 mip이 온 뒤에 그려야 한다.
bool DrawsVirtualTexturePages(const render::RenderMaterialDesc& desc) noexcept {
    bool draws = false;
    ForEachArtifactTraits(desc.artifacts,
                          [&](const material::MaterialShaderTraitsFixed& traits) noexcept {
                              draws = draws || traits.virtualTextureOutputs != 0;
                          });
    return draws;
}

// 모든 mip이 필요한 slot마다 visit를 부른다.
template <class Visitor>
void ForEachWholeResidentSlot(const render::RenderMaterialDesc& desc, Visitor visit) noexcept {
    const bool every = DrawsVirtualTexturePages(desc);
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        for (const material::MaterialTextureSlot& slot : artifact.textures) {
            if ((every || slot.wholeResident) && material::ReadsReferencedTextures(slot.kind)) {
                visit(slot);
            }
        }
    }
}

} // namespace

Result<void> BuildMaterialTextureUsers(const render::RenderMaterialDesc& desc,
                                       Array<TextureUserKind>& out) noexcept {
    out.Clear();
    if (auto resized = out.TryResize(desc.referencedTextureCount); !resized) {
        return resized;
    }

    for (TextureUserKind& user : out) {
        user = TextureUserKind::Streamed;
    }

    ForEachWholeResidentSlot(desc, [&](const material::MaterialTextureSlot& slot) noexcept {
        const uint32 texture = MaterialSlotTexture(slot, desc);
        if (texture != material::NoMaterialReference) {
            out[texture] = TextureUserKind::Full;
        }
    });
    return Result<void>::Success();
}

TextureUserKind MaterialTextureParameterUser(const render::RenderMaterialDesc& desc,
                                             uint32 parameter) noexcept {
    TextureUserKind user = TextureUserKind::Streamed;
    ForEachWholeResidentSlot(desc, [&](const material::MaterialTextureSlot& slot) noexcept {
        user = slot.parameter == parameter ? TextureUserKind::Full : user;
    });
    return user;
}

} // namespace rocks
