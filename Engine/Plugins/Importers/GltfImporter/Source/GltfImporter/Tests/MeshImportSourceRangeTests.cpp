#include "../Private/SourceRange.h"

#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(MeshImportSourceRange_BoundsAndOverflow) {
    using mesh_import::SourceRangeFits;
    CHECK(SourceRangeFits(0, 3, 12, 12, 36));
    CHECK(!SourceRangeFits(0, 3, 12, 12, 35));
    CHECK(SourceRangeFits(36, 0, 12, 12, 36));
    CHECK(!SourceRangeFits(37, 0, 12, 12, 36));
    CHECK(SourceRangeFits(4, 1, MaxSize, 4, 8));
    CHECK(!SourceRangeFits(1, MaxSize, MaxSize, 4, MaxSize));
    CHECK(!SourceRangeFits(MaxSize, 1, 0, 1, MaxSize));
    CHECK(SourceRangeFits(4, MaxSize, 0, 4, 8));
}
