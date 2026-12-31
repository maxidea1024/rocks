#include <Renderer/VirtualShadowMeshInputs.h>

#include <Platform/Memory.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Shared/VirtualShadowMeshLayout.h>

namespace rocks::render {

namespace layout = virtual_shadow_layout;

VirtualShadowMeshPlaces
PlaceVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws) noexcept {
    VirtualShadowMeshPlaces places;
    places.drawLists =
        static_cast<uint32>(draws.candidates.Size() * layout::VirtualShadowMeshCandidateWords);
    places.lights = places.drawLists + static_cast<uint32>(draws.drawLists.Size());
    places.cameras = places.lights +
                     static_cast<uint32>(draws.lights.Size() * layout::VirtualShadowMeshLightWords);
    places.templates = places.cameras + static_cast<uint32>(draws.cameras.Size() *
                                                            layout::VirtualShadowMeshCameraWords);
    places.words = places.templates +
                   static_cast<uint32>(draws.drawCount * layout::VirtualShadowMeshTemplateWords);
    return places;
}

void EncodeVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws,
                                   Span<const VirtualShadowMeshTemplate> templates,
                                   const VirtualShadowMeshPlaces& places,
                                   Span<uint32> out) noexcept {
    uint32* word = out.Data();
    for (const VirtualShadowMeshCandidate& candidate : draws.candidates) {
        word[layout::VirtualShadowMeshCandidateRow] = candidate.row;
        word[layout::VirtualShadowMeshCandidateLight] = candidate.light;
        word[layout::VirtualShadowMeshCandidateMaps] = candidate.maps;
        word[layout::VirtualShadowMeshCandidateFirstDraw] = candidate.firstDraw;
        word[layout::VirtualShadowMeshCandidateDrawCount] = candidate.drawCount;
        word += layout::VirtualShadowMeshCandidateWords;
    }

    word = out.Data() + places.drawLists;
    for (const uint32 draw : draws.drawLists) {
        *word++ = draw;
    }

    word = out.Data() + places.lights;
    for (const VirtualShadowMeshLight& light : draws.lights) {
        word[0] = light.firstMap;
        word[1] = light.firstCamera;
        word[2] = light.cameraCount;
        word += layout::VirtualShadowMeshLightWords;
    }

    word = out.Data() + places.cameras;
    for (const shader::ShaderFloat3& camera : draws.cameras) {
        word[0] = platform::BitCast<uint32>(camera.x);
        word[1] = platform::BitCast<uint32>(camera.y);
        word[2] = platform::BitCast<uint32>(camera.z);
        word += layout::VirtualShadowMeshCameraWords;
    }

    word = out.Data() + places.templates;
    for (const VirtualShadowMeshTemplate& source : templates) {
        word[0] = source.indexCount;
        word[1] = source.firstIndex;
        word[2] = source.instances;
        word += layout::VirtualShadowMeshTemplateWords;
    }
}

} // namespace rocks::render
