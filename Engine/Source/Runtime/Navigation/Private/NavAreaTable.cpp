// area 정의 표(Docs/Design/Navigation 3.6절 NV3a — UE UNavArea·RecastNavMesh area 번호).
#include <Navigation/NavAreaTable.h>

#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <string.h>

namespace rocks {

namespace {

constexpr Color UnknownAreaColor(255, 0, 0);

// 기본 area 하나다(이름 문자열은 Create가 pool에 넣는다).
struct NavBuiltInArea {
    uint8 number;
    const char* name;
    float cost;
    uint16 flags;
    Color color;
};

// UE 값이다(3.6절 — Default·Null 색은 BaseEngine.ini, 나머지는 NavArea_* 생성자).
constexpr NavBuiltInArea NavBuiltInAreas[] = {
    {NavAreaNull, NavAreaNullName, NumericLimits<float>::Max(), 0, Color(38, 38, 38, 64)},
    {NavAreaObstacle, NavAreaObstacleName, NavObstacleAreaCost, 1, Color(127, 51, 0)},
    {NavAreaLowHeight, NavAreaLowHeightName, NavLowHeightAreaCost, 0, Color(0, 0, 128)},
    {NavAreaDefault, NavAreaDefaultName, 1.0f, 1, Color(140, 255, 0, 164)},
};

bool ValidCost(float cost) noexcept {
    return math::IsFinite(cost) && cost >= 0.0f;
}

Result<void> RejectAreas(const char* reason, usize index) noexcept {
    Log::Warning(navigation::LogNavigation, "Navigation areas rejected: area {Index} {Reason}",
                 index, StringView(reason, strlen(reason)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

NavAreaTable::NavAreaTable() noexcept {
    for (const NavBuiltInArea& builtIn : NavBuiltInAreas) {
        NavAreaDefinition& area = areas_[builtIn.number];
        area.defaultCost = builtIn.cost;
        area.fixedAreaEnteringCost = 0.0f;
        area.drawColor = builtIn.color;
        area.areaFlags = builtIn.flags;
        defined_[builtIn.number] = true;
    }
}

Result<void> NavAreaTable::ValidateProject(Span<const NavAreaDefinition> project) noexcept {
    if (project.Size() > NavMaxProjectAreas) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation areas rejected: {Count} project areas (limit {Limit})",
                     project.Size(), NavMaxProjectAreas);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < project.Size(); ++i) {
        const NavAreaDefinition& area = project[i];
        if (area.name.IsNone()) {
            return RejectAreas("has no name", i);
        }

        if (!ValidCost(area.defaultCost) || !ValidCost(area.fixedAreaEnteringCost)) {
            return RejectAreas("has a negative or non-finite cost", i);
        }

        for (usize j = 0; j < i; ++j) {
            if (project[j].name == area.name) {
                return RejectAreas("repeats the name of an earlier area", i);
            }
        }
    }

    return Result<void>::Success();
}

Result<NavAreaTable> NavAreaTable::Create(NamePool* names,
                                          Span<const NavAreaDefinition> project) noexcept {
    if (Result<void> valid = ValidateProject(project); !valid) {
        return Result<NavAreaTable>::Failure(valid.Error());
    }

    if (names == nullptr && !project.IsEmpty()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation areas rejected: project areas need a name pool to be checked "
                     "against the built-in area names");
        return Result<NavAreaTable>::Failure(ErrorCode::InvalidArgument);
    }

    NavAreaTable table;
    if (names != nullptr) {
        for (const NavBuiltInArea& builtIn : NavBuiltInAreas) {
            Result<Name> name = names->TryIntern(StringView(builtIn.name, strlen(builtIn.name)));
            if (!name) {
                return Result<NavAreaTable>::Failure(name.Error());
            }

            table.areas_[builtIn.number].name = name.Value();
        }
    }

    for (usize i = 0; i < project.Size(); ++i) {
        if (table.Find(project[i].name) >= 0) {
            (void)RejectAreas("uses a built-in area name", i);
            return Result<NavAreaTable>::Failure(ErrorCode::InvalidArgument);
        }

        const usize number = NavFirstProjectArea + i;
        table.areas_[number] = project[i];
        table.defined_[number] = true;
    }

    return Result<NavAreaTable>::Success(table);
}

int NavAreaTable::Find(Name name) const noexcept {
    if (name.IsNone()) {
        return -1;
    }

    for (usize area = 0; area < NavMaxAreas; ++area) {
        if (defined_[area] && areas_[area].name == name) {
            return static_cast<int>(area);
        }
    }

    return -1;
}

float NavAreaTable::TravelCost(usize area) const noexcept {
    return IsDefined(area) ? areas_[area].defaultCost : NumericLimits<float>::Max();
}

float NavAreaTable::EnteringCost(usize area) const noexcept {
    return IsDefined(area) ? areas_[area].fixedAreaEnteringCost : 0.0f;
}

uint16 NavAreaTable::Flags(usize area) const noexcept {
    return IsDefined(area) ? areas_[area].areaFlags : static_cast<uint16>(0);
}

Color NavAreaTable::DrawColor(usize area) const noexcept {
    return IsDefined(area) ? areas_[area].drawColor : UnknownAreaColor;
}

} // namespace rocks
