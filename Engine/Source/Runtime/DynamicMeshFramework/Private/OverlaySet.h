#pragma once

#include "CornerGroups.h"

#include <DynamicMesh/MeshAttributes.h>

namespace rocks::detail {

// 메시에 켜진 코너 값 층을 모아 한 번에 견준다.
class OverlaySet {
public:
    // UV 층은 앞에서부터 uvLayers개까지만 본다.
    OverlaySet(const MeshAttributes& attributes, uint32 uvLayers) noexcept {
        for (uint32 layer = 0; layer < uvLayers && layer < attributes.UvLayerCount(); ++layer) {
            Add(attributes.UvLayer(layer));
        }

        Add(attributes.Normals());
        Add(attributes.Tangents());
        Add(attributes.Colors());
    }

    // 두 코너가 모든 층에서 같은 원소를 쓰면 0이다. 둘 다 값이 없는 것도 같은 것으로 본다.
    int32 Compare(const TriangleCorner& left, const TriangleCorner& right) const noexcept {
        for (uint32 layer = 0; layer < count_; ++layer) {
            const uint32 first = layers_[layer]->TriangleElements(left.triangle)[left.corner];
            const uint32 second = layers_[layer]->TriangleElements(right.triangle)[right.corner];
            if (first != second) {
                return first < second ? -1 : 1;
            }
        }

        return 0;
    }

private:
    static constexpr uint32 MaxLayers = MeshAttributes::MaxUvLayers + 3;

    void Add(const MeshOverlayBase* layer) noexcept {
        if (layer != nullptr) {
            layers_[count_++] = layer;
        }
    }

    const MeshOverlayBase* layers_[MaxLayers] = {};
    uint32 count_ = 0;
};

// 코너가 쓰는 원소다. 층이나 값이 없으면 InvalidMeshId다.
inline uint32 ElementOf(const MeshOverlayBase* layer, const TriangleCorner& at) noexcept {
    return layer == nullptr ? InvalidMeshId : layer->TriangleElements(at.triangle)[at.corner];
}

} // namespace rocks::detail
