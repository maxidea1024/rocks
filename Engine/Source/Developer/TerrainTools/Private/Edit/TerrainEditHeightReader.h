#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainGridReader.h"
#include "TerrainHeightReadKind.h"

#include <Base/Guid.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

class TerrainWorldEdit;

// 높이를 읽는 소스다. edit과 layerGuid를 빌려 쓴다.
class TerrainEditHeightReader final : public TerrainGridReader {
public:
    TerrainEditHeightReader(const TerrainWorldEdit& edit, const Guid& layerGuid,
                            TerrainHeightReadKind kind) noexcept
        : edit_(edit), layerGuid_(layerGuid), kind_(kind) {
    }

    Result<TerrainEditAccess> Read(const TerrainVertexRect& rect,
                                   Span<uint16> out) const noexcept override;

    uint16 Background() const noexcept override {
        return TerrainHeightCodec::DefaultHeight;
    }

private:
    const TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    TerrainHeightReadKind kind_ = TerrainHeightReadKind::Layer;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
