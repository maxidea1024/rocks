#include <Renderer/VirtualShadowMeshInputs.h>

#include <Platform/Memory.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Shared/VirtualShadowMeshLayout.h>

namespace rocks::render {

namespace layout = virtual_shadow_layout;

namespace virtual_shadow_mesh_inputs {

static_assert(sizeof(VirtualShadowMeshGroup) ==
              layout::VirtualShadowMeshGroupWords * sizeof(uint32));
static_assert(sizeof(VirtualShadowMeshLight) ==
              layout::VirtualShadowMeshLightWords * sizeof(uint32));
static_assert(layout::VirtualShadowMeshCameraWords == 3);

// 배치가 셰이더와 같은 값들을 out의 first번째 word부터 그대로 옮긴다.
template <typename Value>
void CopyValues(Span<const Value> values, uint32 first, Span<uint32> out) noexcept {
    if (!values.IsEmpty()) {
        platform::MemoryCopy(out.Data() + first, values.Data(), values.Size() * sizeof(Value));
    }
}

} // namespace virtual_shadow_mesh_inputs

VirtualShadowMeshPlaces
PlaceVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws) noexcept {
    const auto words = [](usize count, usize each) noexcept {
        return static_cast<uint32>(count * each);
    };
    VirtualShadowMeshPlaces places;
    places.runs = static_cast<uint32>(draws.batches.Size());
    places.groups = places.runs + words(draws.runs.Size(), sizeof(InstanceRun) / sizeof(uint32));
    places.drawLists =
        places.groups + words(draws.groups.Size(), layout::VirtualShadowMeshGroupWords);
    places.lights = places.drawLists + static_cast<uint32>(draws.drawLists.Size());
    places.cameras =
        places.lights + words(draws.lights.Size(), layout::VirtualShadowMeshLightWords);
    places.templates =
        places.cameras + words(draws.cameras.Size(), layout::VirtualShadowMeshCameraWords);
    places.words =
        places.templates + words(draws.drawCount, layout::VirtualShadowMeshTemplateWords);
    return places;
}

void EncodeVirtualShadowMeshInputs(const VirtualShadowMeshDrawView& draws,
                                   Span<const VirtualShadowMeshTemplate> templates,
                                   const VirtualShadowMeshPlaces& places,
                                   Span<uint32> out) noexcept {
    using namespace virtual_shadow_mesh_inputs;
    CopyValues(draws.batches, 0, out);
    CopyValues(draws.runs, places.runs, out);
    CopyValues(draws.groups, places.groups, out);
    CopyValues(draws.drawLists, places.drawLists, out);
    CopyValues(draws.lights, places.lights, out);
    // ShaderFloat3은 16 byte로 정렬된 형이라 통째로 옮기지 않는다.
    uint32* word = out.Data() + places.cameras;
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
