#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainGridReader.h"

#include <Base/Guid.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainWorldEdit;

// edit layer 하나에 칠한 weight(0–255)를 읽는 소스다. 인자를 모두 빌려 쓴다.
class TerrainEditWeightReader final : public TerrainGridReader {
public:
    TerrainEditWeightReader(const TerrainWorldEdit& edit, const Guid& layerGuid,
                            const AssetId& layerInfo) noexcept
        : edit_(edit), layerGuid_(layerGuid), layerInfo_(layerInfo) {
    }

    Result<TerrainEditAccess> Read(const TerrainVertexRect& rect,
                                   Span<uint16> out) const noexcept override;

    uint16 Background() const noexcept override {
        return 0;
    }

private:
    const TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    const AssetId& layerInfo_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
