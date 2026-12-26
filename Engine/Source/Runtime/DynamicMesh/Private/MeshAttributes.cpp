#include "DynamicMeshStorage.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>

namespace rocks {

MeshEditStatus MeshTriangleLayer::Set(uint32 triangle, uint32 value) noexcept {
    if (!mesh_->IsTriangle(triangle)) {
        return MeshEditStatus::NotATriangle;
    }

    values_.Set(triangle, value);
    ++version_;
    return MeshEditStatus::Ok;
}

MeshEditStatus MeshVertexLayer::Set(uint32 vertex, float value) noexcept {
    if (!mesh_->IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    if (!math::IsFinite(value)) {
        return MeshEditStatus::InvalidValue;
    }

    values_.Set(vertex, value);
    ++version_;
    return MeshEditStatus::Ok;
}

void MeshVertexLayer::Mix(uint32 target, uint32 from, uint32 to, double t) noexcept {
    values_.Set(target, static_cast<float>(double{values_.Get(from)} * (1.0 - t) +
                                           double{values_.Get(to)} * t));
}

template <typename Visit>
void MeshAttributes::ForEachOverlay(Visit&& visit) const noexcept {
    for (const UniquePtr<MeshUvOverlay>& uv : uvs_) {
        visit(static_cast<MeshOverlayBase&>(*uv));
    }

    MeshOverlayBase* const others[] = {normals_.Get(), tangents_.Get(), colors_.Get()};
    for (MeshOverlayBase* const overlay : others) {
        if (overlay != nullptr) {
            visit(*overlay);
        }
    }
}

template <typename Visit>
void MeshAttributes::ForEachTriangleLayer(Visit&& visit) const noexcept {
    if (materials_ != nullptr) {
        visit(*materials_);
    }

    for (const UniquePtr<MeshTriangleLayer>& group : groups_) {
        visit(*group);
    }
}

template <typename Visit>
void MeshAttributes::ForEachVertexLayer(Visit&& visit) const noexcept {
    for (const UniquePtr<MeshVertexLayer>& weight : weights_) {
        visit(*weight);
    }
}

template <typename Layer, typename... Args>
Result<UniquePtr<Layer>> MeshAttributes::MakeLayer(Args&&... args) noexcept {
    auto made = UniquePtr<Layer>::TryMake(uvs_.GetAllocator(), MeshLayerKey(), uvs_.GetAllocator(),
                                          Forward<Args>(args)...);
    if (!made) {
        return made;
    }

    made.Value()->mesh_ = mesh_;
    Result<void> reserved = Result<void>::Success();
    if constexpr (IsSameV<Layer, MeshVertexLayer>) {
        reserved = made.Value()->values_.Reserve(vertexCapacity_);
    } else if constexpr (IsSameV<Layer, MeshTriangleLayer>) {
        reserved = made.Value()->values_.Reserve(triangleCapacity_);
    } else {
        reserved = made.Value()->ReserveTriangles(triangleCapacity_);
    }

    return reserved ? Move(made) : Result<UniquePtr<Layer>>::Failure(reserved.Error());
}

template <typename Layer, typename... Args>
Result<void> MeshAttributes::Enable(UniquePtr<Layer>& slot, Args&&... args) noexcept {
    if (slot != nullptr) {
        return Result<void>::Success();
    }

    auto made = MakeLayer<Layer>(Forward<Args>(args)...);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    slot = Move(made.Value());
    ++version_;
    return Result<void>::Success();
}

template <typename Layer>
void MeshAttributes::Disable(UniquePtr<Layer>& slot) noexcept {
    if (slot != nullptr) {
        // 버전의 합이 되돌아가지 않게 층이 센 것을 남긴다.
        version_ += slot->version_ + 1;
        slot.Reset();
    }
}

template <typename Layer, typename... Args>
Result<void> MeshAttributes::SetLayerCount(Array<UniquePtr<Layer>>& layers, uint32 count,
                                           Args&&... args) noexcept {
    const usize before = layers.Size();
    while (layers.Size() < count) {
        auto made = MakeLayer<Layer>(args...);
        auto added =
            made ? layers.TryPushBack(Move(made.Value())) : Result<void>::Failure(made.Error());
        if (!added) {
            while (layers.Size() > before) {
                (void)layers.TryPopBack();
            }

            return added;
        }
    }

    version_ += layers.Size() > before ? 1 : 0;
    while (layers.Size() > count) {
        Disable(layers.Last());
        (void)layers.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> MeshAttributes::SetUvLayerCount(uint32 count) noexcept {
    return count <= MaxUvLayers ? SetLayerCount(uvs_, count, MeshOverlayBlend::Linear)
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MeshAttributes::SetGroupLayerCount(uint32 count) noexcept {
    return SetLayerCount(groups_, count);
}

Result<void> MeshAttributes::SetWeightLayerCount(uint32 count) noexcept {
    return SetLayerCount(weights_, count);
}

Result<void> MeshAttributes::EnableNormals() noexcept {
    return Enable(normals_, MeshOverlayBlend::Direction);
}

Result<void> MeshAttributes::EnableTangents() noexcept {
    return Enable(tangents_, MeshOverlayBlend::Tangent);
}

Result<void> MeshAttributes::EnableColors() noexcept {
    return Enable(colors_, MeshOverlayBlend::Linear);
}

Result<void> MeshAttributes::EnableMaterialIds() noexcept {
    return Enable(materials_);
}

void MeshAttributes::DisableNormals() noexcept {
    Disable(normals_);
}

void MeshAttributes::DisableTangents() noexcept {
    Disable(tangents_);
}

void MeshAttributes::DisableColors() noexcept {
    Disable(colors_);
}

void MeshAttributes::DisableMaterialIds() noexcept {
    Disable(materials_);
}

uint64 MeshAttributes::Version() const noexcept {
    uint64 version = version_;
    const auto add = [&](const auto& layer) noexcept { version += layer.version_; };
    ForEachOverlay(add);
    ForEachTriangleLayer(add);
    ForEachVertexLayer(add);
    return version;
}

void MeshAttributes::SetMesh(const DynamicMesh* mesh) noexcept {
    mesh_ = mesh;
    const auto set = [&](auto& layer) noexcept { layer.mesh_ = mesh; };
    ForEachOverlay(set);
    ForEachTriangleLayer(set);
    ForEachVertexLayer(set);
}

MeshEditStatus MeshAttributes::Reserve(usize vertexCapacity, usize triangleCapacity) noexcept {
    MeshEditStatus status = MeshEditStatus::Ok;
    if (triangleCapacity > triangleCapacity_) {
        ForEachOverlay([&](MeshOverlayBase& overlay) noexcept {
            if (status == MeshEditStatus::Ok) {
                status = detail::ReserveStatus(overlay.ReserveTriangles(triangleCapacity));
            }
        });
        ForEachTriangleLayer([&](MeshTriangleLayer& layer) noexcept {
            if (status == MeshEditStatus::Ok) {
                status = detail::ReserveStatus(layer.values_.Reserve(triangleCapacity));
            }
        });
        triangleCapacity_ = status == MeshEditStatus::Ok ? triangleCapacity : triangleCapacity_;
    }

    if (status == MeshEditStatus::Ok && vertexCapacity > vertexCapacity_) {
        ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept {
            if (status == MeshEditStatus::Ok) {
                status = detail::ReserveStatus(layer.values_.Reserve(vertexCapacity));
            }
        });
        vertexCapacity_ = status == MeshEditStatus::Ok ? vertexCapacity : vertexCapacity_;
    }

    return status;
}

MeshEditStatus MeshAttributes::ReserveElements(uint32 count) noexcept {
    MeshEditStatus status = MeshEditStatus::Ok;
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept {
        if (status == MeshEditStatus::Ok) {
            status = overlay.ReserveElements(count);
        }
    });
    return status;
}

bool MeshAttributes::CanFlip(uint32 edge) const noexcept {
    bool allowed = true;
    ForEachOverlay([&](const MeshOverlayBase& overlay) noexcept {
        allowed = allowed && overlay.CanFlip(edge);
    });
    return allowed;
}

bool MeshAttributes::CanCollapse(uint32 edge) const noexcept {
    bool allowed = true;
    ForEachOverlay([&](const MeshOverlayBase& overlay) noexcept {
        allowed = allowed && overlay.CanCollapse(edge);
    });
    return allowed;
}

void MeshAttributes::OnAddVertex(uint32 vertex) noexcept {
    // 다시 쓰는 번호에 지운 정점의 값이 남아 있을 수 있다.
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept { layer.values_.Set(vertex, 0.0f); });
}

void MeshAttributes::OnAddTriangle(uint32 triangle) noexcept {
    ForEachTriangleLayer(
        [&](MeshTriangleLayer& layer) noexcept { layer.values_.Set(triangle, 0); });
}

void MeshAttributes::OnRemoveTriangle(uint32 triangle) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnRemoveTriangle(triangle); });
}

void MeshAttributes::OnSetTriangle(uint32 triangle) noexcept {
    OnRemoveTriangle(triangle);
}

void MeshAttributes::OnReverseTriangle(uint32 triangle) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnReverseTriangle(triangle); });
}

void MeshAttributes::OnSplitEdge(const MeshEdgeSplit& split) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnSplitEdge(split); });
    ForEachTriangleLayer([&](MeshTriangleLayer& layer) noexcept {
        for (uint32 side = 0; side < 2; ++side) {
            if (split.triangles[side] != InvalidMeshId) {
                layer.values_.Set(split.newTriangles[side],
                                  layer.values_.Get(split.triangles[side]));
            }
        }
    });
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept {
        layer.Mix(split.newVertex, split.vertices[0], split.vertices[1], split.t);
    });
}

void MeshAttributes::OnFlipEdge(const MeshEdgeFlip& flip) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnFlipEdge(flip); });
}

void MeshAttributes::OnPokeTriangle(const MeshTrianglePoke& poke) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnPokeTriangle(poke); });
    ForEachTriangleLayer([&](MeshTriangleLayer& layer) noexcept {
        const uint32 value = layer.values_.Get(poke.triangle);
        layer.values_.Set(poke.newTriangles[0], value);
        layer.values_.Set(poke.newTriangles[1], value);
    });
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept {
        const double value = double{layer.values_.Get(poke.vertices[0])} * poke.weights.x +
                             double{layer.values_.Get(poke.vertices[1])} * poke.weights.y +
                             double{layer.values_.Get(poke.vertices[2])} * poke.weights.z;
        layer.values_.Set(poke.newVertex, static_cast<float>(value));
    });
}

void MeshAttributes::OnCollapseEdge(const MeshEdgeCollapse& collapse) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnCollapseEdge(collapse); });
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept {
        layer.Mix(collapse.keptVertex, collapse.keptVertex, collapse.removedVertex, collapse.t);
    });
}

void MeshAttributes::OnMergeVertex(uint32 keep, uint32 remove, double t) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnMergeVertex(keep, remove); });
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept { layer.Mix(keep, keep, remove, t); });
}

void MeshAttributes::OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept {
    ForEachOverlay(
        [&](MeshOverlayBase& overlay) noexcept { overlay.OnSplitVertex(vertex, newVertex); });
    ForEachVertexLayer([&](MeshVertexLayer& layer) noexcept {
        layer.values_.Set(newVertex, layer.values_.Get(vertex));
    });
}

void MeshAttributes::OnClear() noexcept {
    ForEachOverlay([](MeshOverlayBase& overlay) noexcept { overlay.Clear(); });
    ForEachTriangleLayer([](MeshTriangleLayer& layer) noexcept { layer.values_.Clear(); });
    ForEachVertexLayer([](MeshVertexLayer& layer) noexcept { layer.values_.Clear(); });
}

void MeshAttributes::OnCompact(const MeshCompactMap& map) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnCompact(map); });
    ForEachTriangleLayer(
        [&](MeshTriangleLayer& layer) noexcept { layer.values_.Compact(map.triangles); });
    ForEachVertexLayer(
        [&](MeshVertexLayer& layer) noexcept { layer.values_.Compact(map.vertices); });
}

MeshAttributes::LayerSet MeshAttributes::Layers() const noexcept {
    return {UvLayerCount(),       GroupLayerCount(),  WeightLayerCount(),   normals_ != nullptr,
            tangents_ != nullptr, colors_ != nullptr, materials_ != nullptr};
}

MeshOverlayBase* MeshAttributes::OverlayAt(uint32 slot) const noexcept {
    if (slot < MaxUvLayers) {
        return slot < uvs_.Size() ? uvs_[slot].Get() : nullptr;
    }

    MeshOverlayBase* const others[] = {normals_.Get(), tangents_.Get(), colors_.Get()};
    return others[slot - MaxUvLayers];
}

MeshTriangleLayer* MeshAttributes::TriangleLayerAt(uint32 slot) const noexcept {
    if (slot == 0) {
        return materials_.Get();
    }

    return slot <= groups_.Size() ? groups_[slot - 1].Get() : nullptr;
}

MeshEditStatus MeshAttributes::PrepareLayers(const LayerSet& wanted,
                                             MeshAttributes& added) noexcept {
    added.mesh_ = mesh_;
    added.vertexCapacity_ = vertexCapacity_;
    added.triangleCapacity_ = triangleCapacity_;
    MeshEditStatus status = MeshEditStatus::Ok;
    const auto keep = [&](const Result<void>& result) noexcept {
        if (status == MeshEditStatus::Ok) {
            status = detail::ReserveStatus(result);
        }
    };
    const auto missing = [](uint32 mine, uint32 theirs) noexcept {
        return theirs > mine ? theirs - mine : 0;
    };
    const LayerSet mine = Layers();
    keep(uvs_.TryReserve(wanted.uvs));
    keep(groups_.TryReserve(wanted.groups));
    keep(weights_.TryReserve(wanted.weights));
    keep(added.SetUvLayerCount(missing(mine.uvs, wanted.uvs)));
    keep(added.SetGroupLayerCount(missing(mine.groups, wanted.groups)));
    keep(added.SetWeightLayerCount(missing(mine.weights, wanted.weights)));
    if (wanted.normals && !mine.normals) {
        keep(added.EnableNormals());
    }

    if (wanted.tangents && !mine.tangents) {
        keep(added.EnableTangents());
    }

    if (wanted.colors && !mine.colors) {
        keep(added.EnableColors());
    }

    if (wanted.materials && !mine.materials) {
        keep(added.EnableMaterialIds());
    }

    return status;
}

MeshOverlayBase* MeshAttributes::PreparedOverlayAt(uint32 slot,
                                                   const MeshAttributes& added) const noexcept {
    MeshOverlayBase* const mine = OverlayAt(slot);
    if (mine != nullptr) {
        return mine;
    }

    // 더할 UV 층은 이미 있는 층 뒤에 붙는다.
    return added.OverlayAt(slot < MaxUvLayers ? slot - UvLayerCount() : slot);
}

void MeshAttributes::DropLayers(const LayerSet& kept) noexcept {
    // 줄이기만 하므로 실패하지 않는다.
    const bool dropped = SetUvLayerCount(kept.uvs) && SetGroupLayerCount(kept.groups) &&
                         SetWeightLayerCount(kept.weights);
    ROCKS_ASSERT(dropped);
    if (!kept.normals) {
        DisableNormals();
    }

    if (!kept.tangents) {
        DisableTangents();
    }

    if (!kept.colors) {
        DisableColors();
    }

    if (!kept.materials) {
        DisableMaterialIds();
    }
}

MeshEditStatus MeshAttributes::PrepareAppend(const MeshAttributes& other,
                                             MeshAttributes& added) noexcept {
    MeshEditStatus status = PrepareLayers(other.Layers(), added);
    for (uint32 slot = 0; slot < OverlaySlots && status == MeshEditStatus::Ok; ++slot) {
        if (const MeshOverlayBase* const theirs = other.OverlayAt(slot); theirs != nullptr) {
            status = PreparedOverlayAt(slot, added)->ReserveAppend(*theirs);
        }
    }

    return status;
}

void MeshAttributes::AdoptLayers(MeshAttributes& added) noexcept {
    // 자리는 PrepareLayers가 잡았다.
    const auto appendAll = [](auto& mine, auto& made) noexcept {
        for (auto& layer : made) {
            const bool pushed = mine.TryPushBack(Move(layer)).IsOk();
            ROCKS_ASSERT(pushed);
        }
    };
    const auto adopt = [](auto& mine, auto& made) noexcept {
        if (made != nullptr) {
            mine = Move(made);
        }
    };
    version_ += added.version_;
    appendAll(uvs_, added.uvs_);
    appendAll(groups_, added.groups_);
    appendAll(weights_, added.weights_);
    adopt(normals_, added.normals_);
    adopt(tangents_, added.tangents_);
    adopt(colors_, added.colors_);
    adopt(materials_, added.materials_);
}

void MeshAttributes::OnAppend(const MeshAttributes& other, const MeshAppendOffsets& offsets,
                              uint32 vertexLimit, uint32 triangleLimit) noexcept {
    const auto appendOverlay = [&](MeshOverlayBase* mine, const MeshOverlayBase* theirs) noexcept {
        if (theirs != nullptr) {
            mine->OnAppend(*theirs, offsets.vertex, offsets.triangle, triangleLimit);
        }
    };
    // other에 없는 층에서는 붙인 요소가 0이다. 번호가 새것이므로 남은 값이 없다.
    const auto appendValues = [](auto* mine, const auto* theirs, uint32 start,
                                 uint32 limit) noexcept {
        for (uint32 id = 0; theirs != nullptr && id < limit; ++id) {
            mine->values_.Set(start + id, theirs->values_.Get(id));
        }
    };
    for (uint32 layer = 0; layer < other.UvLayerCount(); ++layer) {
        appendOverlay(UvLayer(layer), other.UvLayer(layer));
    }

    appendOverlay(normals_.Get(), other.normals_.Get());
    appendOverlay(tangents_.Get(), other.tangents_.Get());
    appendOverlay(colors_.Get(), other.colors_.Get());
    appendValues(materials_.Get(), other.MaterialIds(), offsets.triangle, triangleLimit);
    for (uint32 layer = 0; layer < other.GroupLayerCount(); ++layer) {
        appendValues(GroupLayer(layer), other.GroupLayer(layer), offsets.triangle, triangleLimit);
    }

    for (uint32 layer = 0; layer < other.WeightLayerCount(); ++layer) {
        appendValues(WeightLayer(layer), other.WeightLayer(layer), offsets.vertex, vertexLimit);
    }
}

} // namespace rocks
