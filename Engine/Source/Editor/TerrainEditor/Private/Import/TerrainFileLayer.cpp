// weight 파일을 주고받는 칠 layer 모으기(Docs/Design/Terrain 8.10.6절 TN8e2).
#include "TerrainFileLayer.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> FileLayerAdd(NamePool& names, Name name, const AssetId& layerInfo,
                          Array<TerrainFileLayer>& out) noexcept {
    TerrainFileLayer layer;
    layer.name = name;
    layer.layerInfo = layerInfo;
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto copied = layer.text.TryAssign(lease.Value().View());
    return copied ? out.TryPushBack(Move(layer)) : Move(copied);
}

Result<void> FileLayerRead(const TerrainToolTarget& target, const TerrainInfo& info,
                           Array<TerrainFileLayer>& out) noexcept {
    NamePool* names = target.GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto hole = names->TryIntern(EngineTerrainHoleLayerName);
    if (!hole) {
        return Result<void>::Failure(hole.Error());
    }

    for (usize index = 0; index < info.LayerCount(); ++index) {
        // 구멍은 지형의 목록에 있어도 맨 뒤의 것 하나다.
        const TerrainInfoLayer& layer = info.LayerAt(index);
        if (layer.layerName.IsNone() || layer.layerName == hole.Value() ||
            layer.layerInfo == EngineTerrainHoleLayerId) {
            continue;
        }

        if (auto added = FileLayerAdd(*names, layer.layerName, layer.layerInfo, out); !added) {
            return added;
        }
    }

    return FileLayerAdd(*names, hole.Value(), EngineTerrainHoleLayerId, out);
}

} // namespace

Result<void> CollectTerrainFileLayers(const TerrainToolTarget& target,
                                      Array<TerrainFileLayer>& out) noexcept {
    out.Clear();
    const TerrainInfo* info = target.Info();
    auto read = info != nullptr ? FileLayerRead(target, *info, out) : Result<void>::Success();
    if (!read) {
        out.Clear();
    }

    return read;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
