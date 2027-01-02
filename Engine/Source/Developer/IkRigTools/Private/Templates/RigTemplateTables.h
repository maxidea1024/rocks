#pragma once

#include "RigTemplate.h"

// 알려진 뼈대마다의 표다(Docs/Design/IkRig 6.5절). 표마다 파일 하나다. KnownRigTemplates가 모두를
// 차례대로 준다.

namespace rocks {

const RigTemplate& Ue4MannequinTemplate() noexcept;
const RigTemplate& Ue5MannequinTemplate() noexcept;
const RigTemplate& Daz3dTemplate() noexcept;
const RigTemplate& MixamoTemplate() noexcept;
const RigTemplate& CharacterCreator4Template() noexcept;
const RigTemplate& XsensTemplate() noexcept;
const RigTemplate& MGearTemplate() noexcept;
const RigTemplate& HumanIkTemplate() noexcept;
const RigTemplate& ViconTemplate() noexcept;
const RigTemplate& OptiTrackTemplate() noexcept;
const RigTemplate& MocopiTemplate() noexcept;
const RigTemplate& AdvancedSkeletonTemplate() noexcept;
const RigTemplate& MoveOneTemplate() noexcept;
const RigTemplate& QualisysTemplate() noexcept;
const RigTemplate& FortniteHumanoidTemplate() noexcept;
const RigTemplate& FortniteQuadrupedTemplate() noexcept;
const RigTemplate& FortniteRaptorTemplate() noexcept;
const RigTemplate& FortniteAmphibianTemplate() noexcept;
const RigTemplate& FortniteButtercakeTemplate() noexcept;
const RigTemplate& FortniteBipedTemplate() noexcept;
const RigTemplate& RokokoTemplate() noexcept;
const RigTemplate& RigifyTemplate() noexcept;

} // namespace rocks
