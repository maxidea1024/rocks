#include <HlodBuild/IsSameHlodData.h>

#include <HlodBuild/HlodDataValues.h>

namespace rocks {

namespace {

bool AreSameRows(const HlodGridRecord& left, const HlodGridRecord& right) noexcept {
    return left == right;
}

bool AreSameRows(const HlodCellRecord& left, const HlodCellRecord& right) noexcept {
    return left.cell == right.cell && left.name.View() == right.name.View() &&
           left.stage == right.stage && left.rows == right.rows;
}

bool AreSameRows(const SoftObjectRef<Object>& left, const SoftObjectRef<Object>& right) noexcept {
    return left.asset == right.asset;
}

bool AreSameRows(const HlodActorRecord& left, const HlodActorRecord& right) noexcept;

template <class Row>
bool AreSameTables(const Array<Row>& left, const Array<Row>& right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = AreSameRows(left[index], right[index]);
    }

    return isSame;
}

bool AreSameRows(const HlodActorRecord& left, const HlodActorRecord& right) noexcept {
    return left.entity == right.entity && left.sourceCell == right.sourceCell &&
           AreSameRows(left.layer, right.layer) && left.stage == right.stage &&
           left.grid == right.grid && left.boundsMin == right.boundsMin &&
           left.boundsMax == right.boundsMax &&
           AreSameTables(left.worldLayers, right.worldLayers) && left.key == right.key &&
           left.content == right.content && AreSameTables(left.assets, right.assets);
}

} // namespace

bool IsSameHlodData(const HlodDataValues& left, const HlodDataValues& right) noexcept {
    return AreSameTables(left.grids, right.grids) && AreSameTables(left.cells, right.cells) &&
           AreSameTables(left.actors, right.actors);
}

} // namespace rocks
