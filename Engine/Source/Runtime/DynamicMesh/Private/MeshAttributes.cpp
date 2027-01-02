#include "DynamicMeshStorage.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>

namespace rocks {

namespace {

template <typename Layer>
inline constexpr bool IsVertexLayerV =
    IsSameV<Layer, MeshVertexLayer> || IsSameV<Layer, MeshSkinLayer> ||
    IsSameV<Layer, MeshMorphLayer>;

// other의 층 가운데 mine에 이름이 없는 것의 수다.
template <typename Layer, typename Find>
uint32 CountUnnamed(const Array<UniquePtr<Layer>>& other, const Find& find) noexcept {
    uint32 count = 0;
    for (const UniquePtr<Layer>& layer : other) {
        count += find(layer->Name()) == InvalidMeshId ? 1 : 0;
    }

    return count;
}

} // namespace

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

void MeshVertexLayer::Mix(uint32 target, const MeshIndexTriple& from,
                          const Vec3d& weights) noexcept {
    const double value = double{values_.Get(from[0])} * weights.x +
                         double{values_.Get(from[1])} * weights.y +
                         double{values_.Get(from[2])} * weights.z;
    values_.Set(target, static_cast<float>(value));
}

MeshEditStatus MeshSkinLayer::Set(uint32 vertex, const MeshBoneWeights& value) noexcept {
    if (!mesh_->IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    values_.Set(vertex, value);
    ++version_;
    return MeshEditStatus::Ok;
}

void MeshSkinLayer::Mix(uint32 target, uint32 from, uint32 to, double t) noexcept {
    const MeshBoneWeights sets[] = {values_.Get(from), values_.Get(to)};
    const double factors[] = {1.0 - t, t};
    values_.Set(target, MeshBoneWeights::Blend(sets, factors));
}

void MeshSkinLayer::Mix(uint32 target, const MeshIndexTriple& from, const Vec3d& weights) noexcept {
    const MeshBoneWeights sets[] = {values_.Get(from[0]), values_.Get(from[1]),
                                    values_.Get(from[2])};
    const double factors[] = {weights.x, weights.y, weights.z};
    values_.Set(target, MeshBoneWeights::Blend(sets, factors));
}

MeshEditStatus MeshMorphLayer::Set(uint32 vertex, const Vec3& value) noexcept {
    if (!mesh_->IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    if (!value.IsFinite()) {
        return MeshEditStatus::InvalidValue;
    }

    values_.Set(vertex, value);
    ++version_;
    return MeshEditStatus::Ok;
}

void MeshMorphLayer::Mix(uint32 target, uint32 from, uint32 to, double t) noexcept {
    values_.Set(target, Vec3(Vec3d(values_.Get(from)) * (1.0 - t) + Vec3d(values_.Get(to)) * t));
}

void MeshMorphLayer::Mix(uint32 target, const MeshIndexTriple& from,
                         const Vec3d& weights) noexcept {
    values_.Set(target, Vec3(Vec3d(values_.Get(from[0])) * weights.x +
                             Vec3d(values_.Get(from[1])) * weights.y +
                             Vec3d(values_.Get(from[2])) * weights.z));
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

    for (const UniquePtr<MeshSkinLayer>& skin : skins_) {
        visit(*skin);
    }

    for (const UniquePtr<MeshMorphLayer>& morph : morphs_) {
        visit(*morph);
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
    if constexpr (IsVertexLayerV<Layer>) {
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

template <typename Layer>
uint32 MeshAttributes::FindNamed(const Array<UniquePtr<Layer>>& layers, StringView name) noexcept {
    for (uint32 layer = 0; layer < layers.Size(); ++layer) {
        if (EqualsIgnoringAsciiCase(layers[layer]->Name(), name)) {
            return layer;
        }
    }

    return InvalidMeshId;
}

template <typename Layer>
Result<uint32> MeshAttributes::AddNamed(Array<UniquePtr<Layer>>& layers, StringView name) noexcept {
    using Added = Result<uint32>;
    if (const uint32 found = FindNamed(layers, name); found != InvalidMeshId) {
        return Added::Success(found);
    }

    auto made = name.ByteCount() <= MaxLayerNameBytes
                    ? MakeLayer<Layer>()
                    : Result<UniquePtr<Layer>>::Failure(ErrorCode::InvalidArgument);
    if (!made) {
        return Added::Failure(made.Error());
    }

    if (auto named = made.Value()->name_.TryAssign(name); !named) {
        return Added::Failure(named.Error());
    }

    if (auto pushed = layers.TryPushBack(Move(made.Value())); !pushed) {
        return Added::Failure(pushed.Error());
    }

    ++version_;
    return Added::Success(static_cast<uint32>(layers.Size()) - 1);
}

template <typename Layer>
bool MeshAttributes::RemoveNamed(Array<UniquePtr<Layer>>& layers, uint32 layer) noexcept {
    if (layer >= layers.Size()) {
        return false;
    }

    Disable(layers[layer]);
    const bool removed = layers.TryRemoveAt(layer).IsOk();
    ROCKS_ASSERT(removed);
    return true;
}

template <typename Layer>
Result<void> MeshAttributes::RenameNamed(Array<UniquePtr<Layer>>& layers, uint32 layer,
                                         StringView name) noexcept {
    const uint32 found = FindNamed(layers, name);
    if (layer >= layers.Size() || (found != InvalidMeshId && found != layer) ||
        name.ByteCount() > MaxLayerNameBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto named = layers[layer]->name_.TryAssign(name);
    version_ += named ? 1 : 0;
    return named;
}

Result<uint32> MeshAttributes::AddSkinLayer(StringView name) noexcept {
    return AddNamed(skins_, name);
}

Result<uint32> MeshAttributes::AddMorphLayer(StringView name) noexcept {
    return name.IsEmpty() ? Result<uint32>::Failure(ErrorCode::InvalidArgument)
                          : AddNamed(morphs_, name);
}

bool MeshAttributes::RemoveSkinLayer(uint32 layer) noexcept {
    return RemoveNamed(skins_, layer);
}

bool MeshAttributes::RemoveMorphLayer(uint32 layer) noexcept {
    return RemoveNamed(morphs_, layer);
}

Result<void> MeshAttributes::RenameSkinLayer(uint32 layer, StringView name) noexcept {
    return RenameNamed(skins_, layer, name);
}

Result<void> MeshAttributes::RenameMorphLayer(uint32 layer, StringView name) noexcept {
    return name.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                          : RenameNamed(morphs_, layer, name);
}

uint32 MeshAttributes::FindSkinLayer(StringView name) const noexcept {
    return FindNamed(skins_, name);
}

uint32 MeshAttributes::FindMorphLayer(StringView name) const noexcept {
    return FindNamed(morphs_, name);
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
        ForEachVertexLayer([&](auto& layer) noexcept {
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
    ForEachVertexLayer([&](auto& layer) noexcept { layer.values_.Set(vertex, {}); });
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
    ForEachVertexLayer([&](auto& layer) noexcept {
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
    ForEachVertexLayer(
        [&](auto& layer) noexcept { layer.Mix(poke.newVertex, poke.vertices, poke.weights); });
}

void MeshAttributes::OnCollapseEdge(const MeshEdgeCollapse& collapse) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnCollapseEdge(collapse); });
    ForEachVertexLayer([&](auto& layer) noexcept {
        layer.Mix(collapse.keptVertex, collapse.keptVertex, collapse.removedVertex, collapse.t);
    });
}

void MeshAttributes::OnMergeVertex(uint32 keep, uint32 remove, double t) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnMergeVertex(keep, remove); });
    ForEachVertexLayer([&](auto& layer) noexcept { layer.Mix(keep, keep, remove, t); });
}

void MeshAttributes::OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept {
    ForEachOverlay(
        [&](MeshOverlayBase& overlay) noexcept { overlay.OnSplitVertex(vertex, newVertex); });
    ForEachVertexLayer(
        [&](auto& layer) noexcept { layer.values_.Set(newVertex, layer.values_.Get(vertex)); });
}

void MeshAttributes::OnClear() noexcept {
    ForEachOverlay([](MeshOverlayBase& overlay) noexcept { overlay.Clear(); });
    ForEachTriangleLayer([](MeshTriangleLayer& layer) noexcept { layer.values_.Clear(); });
    ForEachVertexLayer([](auto& layer) noexcept { layer.values_.Clear(); });
}

void MeshAttributes::OnCompact(const MeshCompactMap& map) noexcept {
    ForEachOverlay([&](MeshOverlayBase& overlay) noexcept { overlay.OnCompact(map); });
    ForEachTriangleLayer(
        [&](MeshTriangleLayer& layer) noexcept { layer.values_.Compact(map.triangles); });
    ForEachVertexLayer([&](auto& layer) noexcept { layer.values_.Compact(map.vertices); });
}

MeshAttributes::LayerSet MeshAttributes::Layers() const noexcept {
    return {UvLayerCount(),        GroupLayerCount(),    WeightLayerCount(),
            normals_ != nullptr,   tangents_ != nullptr, colors_ != nullptr,
            materials_ != nullptr, SkinLayerCount(),     MorphLayerCount()};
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
    keep(skins_.TryReserve(wanted.skins));
    keep(morphs_.TryReserve(wanted.morphs));
    // 이름은 부르는 쪽이 정한다.
    keep(added.SetLayerCount(added.skins_, missing(mine.skins, wanted.skins)));
    keep(added.SetLayerCount(added.morphs_, missing(mine.morphs, wanted.morphs)));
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
                         SetWeightLayerCount(kept.weights) && SetLayerCount(skins_, kept.skins) &&
                         SetLayerCount(morphs_, kept.morphs);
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
    const auto findSkin = [&](StringView name) noexcept { return FindSkinLayer(name); };
    const auto findMorph = [&](StringView name) noexcept { return FindMorphLayer(name); };
    LayerSet wanted = other.Layers();
    // 이름이 있는 층은 차례가 아니라 이름으로 잇는다.
    wanted.skins = SkinLayerCount() + CountUnnamed(other.skins_, findSkin);
    wanted.morphs = MorphLayerCount() + CountUnnamed(other.morphs_, findMorph);
    MeshEditStatus status = PrepareLayers(wanted, added);
    const auto name = [&](auto& layers, const auto& theirs, const auto& find) noexcept {
        usize next = 0;
        for (const auto& layer : theirs) {
            if (status == MeshEditStatus::Ok && find(layer->Name()) == InvalidMeshId) {
                status = detail::ReserveStatus(layers[next++]->name_.TryAssign(layer->Name()));
            }
        }
    };
    name(added.skins_, other.skins_, findSkin);
    name(added.morphs_, other.morphs_, findMorph);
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
    appendAll(skins_, added.skins_);
    appendAll(morphs_, added.morphs_);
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

    for (const UniquePtr<MeshSkinLayer>& layer : other.skins_) {
        appendValues(SkinLayer(FindSkinLayer(layer->Name())), layer.Get(), offsets.vertex,
                     vertexLimit);
    }

    for (const UniquePtr<MeshMorphLayer>& layer : other.morphs_) {
        appendValues(MorphLayer(FindMorphLayer(layer->Name())), layer.Get(), offsets.vertex,
                     vertexLimit);
    }
}

} // namespace rocks
