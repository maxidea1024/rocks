#include "MaterialTextureUsers.h"

#include <MaterialSchema/MaterialArtifact.h>

#include "MaterialSlotTexture.h"

namespace rocks {

namespace {

// 모든 mip이 필요한 slot마다 visit를 부른다. sparse volume texture의 번호는 다른 표의 것이다.
template <class Visitor>
void ForEachWholeResidentSlot(const render::RenderMaterialDesc& desc, Visitor visit) noexcept {
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        for (const material::MaterialTextureSlot& slot : artifact.textures) {
            if (slot.wholeResident &&
                slot.kind != material::MaterialTextureKind::SparseVolumeTexture) {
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
