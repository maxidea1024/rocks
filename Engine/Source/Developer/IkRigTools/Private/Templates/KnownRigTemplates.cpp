#include "KnownRigTemplates.h"

#include "RigTemplateTables.h"

namespace rocks {

// 차례는 UE와 같다.
Span<const RigTemplateSource> KnownRigTemplates() noexcept {
    static constexpr RigTemplateSource sources[] = {
        &Ue4MannequinTemplate,
        &Ue5MannequinTemplate,
        &Daz3dTemplate,
        &MixamoTemplate,
        &CharacterCreator4Template,
        &XsensTemplate,
        &MGearTemplate,
        &HumanIkTemplate,
        &ViconTemplate,
        &OptiTrackTemplate,
        &MocopiTemplate,
        &AdvancedSkeletonTemplate,
        &MoveOneTemplate,
        &QualisysTemplate,
        &FortniteHumanoidTemplate,
        &FortniteQuadrupedTemplate,
        &FortniteRaptorTemplate,
        &FortniteAmphibianTemplate,
        &FortniteButtercakeTemplate,
        &FortniteBipedTemplate,
        &RokokoTemplate,
        &RigifyTemplate,
    };
    return sources;
}

} // namespace rocks
