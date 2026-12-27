#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// IkHierarchy를 만들 재료다. 모든 배열의 번호는 본 번호다(PoseSkeleton의 번호와 같다).
struct IkHierarchyInput {
    Span<const Name> names;
    // 부모 번호다. 루트는 −1이고, 부모는 늘 자식보다 앞이다.
    Span<const int32> parents;
    // 기준 pose의 local 변환이다.
    Span<const Transform3f> referenceLocal;
    // 이 번호부터는 가상 본이다. 가상 본이 없으면 본 수와 같다.
    uint32 rawBoneCount = 0;
    // 본마다 이번 LOD에서 계산하는지다. 비어 있으면 모두 계산한다.
    Span<const bool> evaluated;
};

} // namespace rocks
