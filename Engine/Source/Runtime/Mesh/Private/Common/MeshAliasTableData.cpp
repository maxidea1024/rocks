#include <Mesh/Common/MeshAliasTableData.h>

#include <Core/Math/MathUtility.h>

// 쿠킹한 가중 alias 표의 로드
// 검사다(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md).
namespace rocks {

bool IsValidMeshAliasTable(const MeshAliasTableData& table, usize count) noexcept {
    if (table.probabilities.Size() != count || table.aliases.Size() != count ||
        !math::IsFinite(table.totalWeight) || table.totalWeight < 0.0f ||
        (count == 0 && table.totalWeight != 0.0f)) {
        return false;
    }

    for (const float probability : table.probabilities) {
        if (!(probability >= 0.0f && probability <= 1.0f)) {
            return false;
        }
    }

    for (const int32 alias : table.aliases) {
        if (alias < 0 || static_cast<usize>(alias) >= count) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
