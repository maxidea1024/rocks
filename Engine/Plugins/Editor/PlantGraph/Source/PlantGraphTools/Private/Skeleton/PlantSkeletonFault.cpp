// 뼈대 규칙의 문구(Docs/Design/Foliage 15.2절).
#include <PlantGraphTools/Skeleton/PlantSkeletonFault.h>

namespace rocks::plant {

StringView PlantSkeletonFaultMessage(PlantSkeletonFault fault) noexcept {
    switch (fault) {
    case PlantSkeletonFault::None:
        return {};
    case PlantSkeletonFault::TooLarge:
        return "The plant has too many points or branches.";
    case PlantSkeletonFault::BadValue:
        return "A point has a value that is not finite, or a negative radius or length.";
    case PlantSkeletonFault::GrowthSize:
        return "The growth data does not match the points.";
    case PlantSkeletonFault::BadNumber:
        return "A bud or branch number is zero, used twice, or not below the next number.";
    case PlantSkeletonFault::BadRange:
        return "A branch does not list its points correctly.";
    case PlantSkeletonFault::BadParent:
        return "A branch has a parent that does not exist or that grows from the branch itself.";
    case PlantSkeletonFault::BadPlant:
        return "A branch does not match the plant or generation of its parent.";
    case PlantSkeletonFault::BadSharing:
        return "A branch does not start on its parent, or two branches share other points.";
    case PlantSkeletonFault::LoosePoint:
        return "A point belongs to no branch.";
    }

    return {};
}

} // namespace rocks::plant
