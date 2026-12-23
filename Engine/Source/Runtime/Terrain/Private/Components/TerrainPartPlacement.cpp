// 렌더·충돌 지형 component의 등록 배치(Docs/Design/Terrain 2.2절 TN2b 세부·4.6절 1).
#include "TerrainPartPlacement.h"

#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::terrain {

namespace {

// 회전 0인지다. q와 −q는 같은 회전이므로 −항등도 받는다.
bool TerrainPartIsIdentityRotation(const Quatd& rotation) noexcept {
    const Quatd negatedIdentity(0.0, 0.0, 0.0, -1.0);
    return rotation == Quatd::Identity() || rotation == negatedIdentity;
}

bool TerrainPartHasExpectedTransform(const Transform& current, const Transform& expected) noexcept {
    return current.translation == expected.translation &&
           TerrainPartIsIdentityRotation(current.rotation) && current.scale == expected.scale;
}

} // namespace

Vec3d ExpectedPartLocation(IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept {
    return Vec3d(static_cast<double>(sectionBase.x - proxySectionBase.x),
                 static_cast<double>(sectionBase.y - proxySectionBase.y), 0.0);
}

Result<void> PlaceTerrainPart(PrimitiveComponent& part, StringView kind, ObjectHandle root,
                              IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept {
    // 붙지 않았으면 주인 root에 붙인다(UE는 만드는 쪽이 SetupAttachment로 root에 붙인다). 다른
    // 부모에 붙어 있으면 sectionBase 자리를 뜻할 수 없으므로 거부한다.
    if (root.IsNull()) {
        Log::Error(LogTerrain,
                   "{Kind} at section ({X}, {Y}) rejected: its terrain proxy has no root component",
                   kind, sectionBase.x, sectionBase.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 부모가 없던 부품의 transform은 주인 기준이 아니다(지운 component를 되살릴 때는 떼면서 남은
    // World transform이다). 어긋난 자료가 아니므로 Warning 없이 자리를 정한다.
    const bool arrivedDetached = part.Parent().IsNull();
    if (arrivedDetached) {
        if (auto attached = part.AttachTo(root); !attached) {
            Log::Error(LogTerrain,
                       "{Kind} at section ({X}, {Y}) rejected: it could not be attached to its "
                       "terrain proxy root: {Error}",
                       kind, sectionBase.x, sectionBase.y, ErrorCodeName(attached.Error()));
            return attached;
        }
    } else if (part.Parent() != root) {
        Log::Error(LogTerrain,
                   "{Kind} at section ({X}, {Y}) rejected: it is attached to another component "
                   "instead of its terrain proxy root",
                   kind, sectionBase.x, sectionBase.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE는 위치에서 SectionBase를 거꾸로 고치는 검사도 하지만(Landscape.cpp:1369–1380) Rocks는
    // sectionBase를 원본으로 하는 한 방향만 둔다(:1383–1395). UE 에디터는 X·Y만 허용 오차로 보지만
    // Rocks는 Z·회전·scale까지 정확히 맞춘다(2.2절).
    const Transform expected(Quatd::Identity(), ExpectedPartLocation(sectionBase, proxySectionBase),
                             Vec3d::One());
    const Transform current = part.RelativeTransform();
    if (TerrainPartHasExpectedTransform(current, expected)) {
        return Result<void>::Success();
    }

    if (!arrivedDetached) {
        Log::Warning(LogTerrain,
                     "{Kind} at section ({X}, {Y}) had relative location ({OldX}, {OldY}, {OldZ}) "
                     "that disagrees with its section base; moved to ({NewX}, {NewY}, 0)",
                     kind, sectionBase.x, sectionBase.y, current.translation.x,
                     current.translation.y, current.translation.z, expected.translation.x,
                     expected.translation.y);
    }

    if (auto moved = part.SetRelativeTransform(expected); !moved) {
        Log::Error(LogTerrain,
                   "{Kind} at section ({X}, {Y}) rejected: its relative transform could not be "
                   "corrected: {Error}",
                   kind, sectionBase.x, sectionBase.y, ErrorCodeName(moved.Error()));
        return moved;
    }

    return Result<void>::Success();
}

} // namespace rocks::terrain
