// 지형 component 더하기와 지우기(Docs/Design/Terrain 7.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainComponentSetup.h"
#include "TerrainEditLayerOpsShared.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView ComponentOpsAdd("add");
constexpr StringView ComponentOpsRemove("delete");

// 붓 첫 칸의 가운데 맞춤 나눗수다(UE (BrushSize − 1) / 2.0).
constexpr double ComponentOpsBrushCenterDivisor = 2.0;

// 입력 거부다(Warning과 InvalidArgument — 아무것도 바꾸지 않는다).
Result<void> ComponentOpsRefuse(const Guid& terrain, StringView operation,
                                StringView reason) noexcept {
    Log::Warning(LogTerrainTools, "Terrain {Terrain} cannot {Operation} components: {Reason}",
                 terrain, operation, reason);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 원인 Error를 남기고 그 오류를 돌려준다.
Result<void> ComponentOpsFailed(const Guid& terrain, StringView operation, StringView what,
                                ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} component {Operation} operation could not {What}: {Error}",
               terrain, operation, what, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 만들 칸 하나다.
struct ComponentOpsCell {
    IntVec2 key;
    TerrainComponentEditData editData;
};

// edit layer 하나의 번호와 도구 편집 여부다.
struct ComponentOpsLayer {
    Guid guid;
    bool editingTools = false;
};

// 이웃 높이를 모으는 자리다. 칸과 layer마다 다시 쓴다.
class ComponentOpsNeighborHeights {
public:
    explicit ComponentOpsNeighborHeights(int32 componentSizeQuads) noexcept
        : last_(static_cast<usize>(componentSizeQuads)) {
    }

    Result<void> Reserve() noexcept {
        for (Array<uint16>* line : {&left_, &right_, &top_, &bottom_}) {
            if (auto resized = line->TryResize(last_ + 1); !resized) {
                return resized;
            }
        }

        return Result<void>::Success();
    }

    void Reset() noexcept {
        missing_ = TerrainMissingHeights{};
    }

    // 칸에서 offset만큼 떨어진 이웃의 높이 평면에서 겹치는 줄이나 정점을 옮긴다.
    void Take(IntVec2 offset, Span<const uint16> heights) noexcept {
        const usize verts = last_ + 1;
        // 칸의 작은 쪽 이웃이면 이웃의 마지막 줄, 큰 쪽 이웃이면 첫 줄이 겹친다.
        const usize column = offset.x < 0 ? last_ : 0;
        const usize row = offset.y < 0 ? last_ : 0;
        if (offset.x != 0 && offset.y != 0) {
            const usize corner = (offset.x > 0 ? 1u : 0u) + (offset.y > 0 ? 2u : 0u);
            missing_.corners[corner] = heights[row * verts + column];
            return;
        }

        if (offset.x != 0) {
            Array<uint16>& line = offset.x < 0 ? left_ : right_;
            for (usize y = 0; y < verts; ++y) {
                line[y] = heights[y * verts + column];
            }

            (offset.x < 0 ? missing_.left : missing_.right) = line.View();
            return;
        }

        Array<uint16>& line = offset.y < 0 ? top_ : bottom_;
        for (usize x = 0; x < verts; ++x) {
            line[x] = heights[row * verts + x];
        }

        (offset.y < 0 ? missing_.top : missing_.bottom) = line.View();
    }

    const TerrainMissingHeights& Missing() const noexcept {
        return missing_;
    }

private:
    usize last_ = 0;
    Array<uint16> left_{TerrainAllocator()};
    Array<uint16> right_{TerrainAllocator()};
    Array<uint16> top_{TerrainAllocator()};
    Array<uint16> bottom_{TerrainAllocator()};
    TerrainMissingHeights missing_;
};

// 더한 뒤의 칸 범위가 한 변 상한 안이고 정점 좌표가 int32에 드는지 본다.
Result<void> ComponentOpsCheckBounds(const TerrainInfo& info, Span<const IntVec2> keys) noexcept {
    IntVec2 minimum;
    IntVec2 maximum;
    if (!info.ComponentBounds(minimum, maximum)) {
        return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsAdd,
                                  "the terrain has no component to continue from");
    }

    int64 minX = minimum.x;
    int64 minY = minimum.y;
    int64 maxX = maximum.x;
    int64 maxY = maximum.y;
    for (const IntVec2& key : keys) {
        minX = key.x < minX ? key.x : minX;
        minY = key.y < minY ? key.y : minY;
        maxX = key.x > maxX ? key.x : maxX;
        maxY = key.y > maxY ? key.y : maxY;
    }

    const int64 quads = info.ComponentSizeQuads();
    const int64 limit = TerrainSizing::MaxComponentCount(info.ComponentSizeQuads());
    // 이미 상한을 넘은 지형도 그 범위 안에는 더할 수 있다.
    const int64 countX = maxX - minX + 1;
    const int64 countY = maxY - minY + 1;
    const bool growsX = countX > static_cast<int64>(maximum.x) - minimum.x + 1;
    const bool growsY = countY > static_cast<int64>(maximum.y) - minimum.y + 1;
    if ((growsX && countX > limit) || (growsY && countY > limit)) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} cannot add components: {X} x {Y} components of {Quads} "
                     "quads exceed the limit of {Max} components per side",
                     info.TerrainGuid(), countX, countY, quads, limit);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr int64 Lowest = NumericLimits<int32>::Min();
    constexpr int64 Highest = NumericLimits<int32>::Max();
    if (minX * quads < Lowest || minY * quads < Lowest || (maxX + 1) * quads > Highest ||
        (maxY + 1) * quads > Highest) {
        return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsAdd,
                                  "the components are too far from the terrain origin");
    }

    return Result<void>::Success();
}

// 빈 칸을 만들 순서로 out에 담는다. 행 우선이되 이웃(있는 component나 앞에 담은 칸)이 있는 칸부터
// 담고, planned에 칸마다 번호를 적는다. 겹치거나 이어지지 않는 칸이 있으면 거부다.
Result<void> ComponentOpsPlan(const TerrainInfo& info, Span<const IntVec2> keys,
                              Array<IntVec2>& out, HashMap<uint64, usize>& planned) noexcept {
    Array<IntVec2> pending(TerrainAllocator());
    if (auto reserved = pending.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (const IntVec2& key : keys) {
        (void)pending.TryPushBack(key);
    }

    algo::Sort(pending.View(), &TerrainComponentKeys::Less);
    for (usize index = 1; index < pending.Size(); ++index) {
        if (pending[index] == pending[index - 1]) {
            return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsAdd,
                                      "the same cell is listed twice");
        }
    }

    if (auto reserved = out.TryReserve(pending.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = planned.Reserve(pending.Size()); !reserved) {
        return reserved;
    }

    // 남은 칸을 앞으로 모으며 되풀이한다.
    usize remaining = 0;
    for (const IntVec2& key : pending) {
        if (info.FindComponent(key).IsNull()) {
            pending[remaining++] = key;
        }
    }

    while (remaining > 0) {
        usize kept = 0;
        for (usize index = 0; index < remaining; ++index) {
            const IntVec2 key = pending[index];
            bool connected = false;
            for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
                const IntVec2 neighbor = key + offset;
                if (!info.FindComponent(neighbor).IsNull() ||
                    planned.Find(TerrainComponentKeys::Pack(neighbor)) != nullptr) {
                    connected = true;
                    break;
                }
            }

            if (!connected) {
                pending[kept++] = key;
                continue;
            }

            if (auto noted = planned.Insert(TerrainComponentKeys::Pack(key), out.Size()); !noted) {
                return Result<void>::Failure(noted.Error());
            }

            (void)out.TryPushBack(key);
        }

        if (kept == remaining) {
            return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsAdd,
                                      "a cell does not touch the terrain");
        }

        remaining = kept;
    }

    return Result<void>::Success();
}

// 주인의 edit layer 번호와 도구 편집 여부를 읽는다.
Result<void> ComponentOpsReadLayers(World& world, ObjectHandle owner,
                                    Array<ComponentOpsLayer>& out) noexcept {
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, owner, stack); !read) {
        return read;
    }

    for (usize index = 0; index < stack.layers.Size(); ++index) {
        auto facts = TerrainLayerOpsReadFacts(world, stack.layers[index]);
        if (!facts) {
            return Result<void>::Failure(facts.Error());
        }

        const ComponentOpsLayer layer{stack.guids[index], facts.Value().editingTools};
        if (auto pushed = out.TryPushBack(layer); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 있는 component의 layer 높이를 이웃 높이로 옮긴다. 편집 소스나 항목이 없으면 InvalidArgument다.
Result<void> ComponentOpsTakeExisting(World& world, ObjectHandle component, const Guid& layer,
                                      usize vertexCount, IntVec2 offset,
                                      ComponentOpsNeighborHeights& neighbors) noexcept {
    return world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            const TerrainComponentEditData* data = value.EditData();
            const TerrainEditLayerData* entry = data != nullptr ? data->FindLayer(layer) : nullptr;
            if (entry == nullptr || entry->heights.Size() != vertexCount) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            neighbors.Take(offset, entry->heights.View());
            return Result<void>::Success();
        });
}

// 새 칸들의 편집 소스를 만든다. World를 바꾸지 않는다.
Result<void> ComponentOpsBuildCells(World& world, const TerrainInfo& info,
                                    Span<const IntVec2> order,
                                    const HashMap<uint64, usize>& planned,
                                    Span<const ComponentOpsLayer> layers,
                                    Array<ComponentOpsCell>& out) noexcept {
    const Guid& guid = info.TerrainGuid();
    const int32 quads = info.ComponentSizeQuads();
    ComponentOpsNeighborHeights neighbors(quads);
    if (auto reserved = neighbors.Reserve(); !reserved) {
        return ComponentOpsFailed(guid, ComponentOpsAdd, "reserve the neighbor heights",
                                  reserved.Error());
    }

    if (auto reserved = out.TryReserve(order.Size()); !reserved) {
        return ComponentOpsFailed(guid, ComponentOpsAdd, "reserve the component data",
                                  reserved.Error());
    }

    for (usize index = 0; index < order.Size(); ++index) {
        const IntVec2 key = order[index];
        auto created = TerrainComponentEditData::TryCreate(quads);
        if (!created) {
            return ComponentOpsFailed(guid, ComponentOpsAdd, "make the component data",
                                      created.Error());
        }

        ComponentOpsCell cell{key, Move(created.Value())};
        const usize vertexCount = cell.editData.VertexCount();
        for (const ComponentOpsLayer& layer : layers) {
            // 높이는 모두 32768이고 weight는 없다.
            auto entry = cell.editData.TryAddLayer(layer.guid);
            if (!entry) {
                return ComponentOpsFailed(guid, ComponentOpsAdd, "make the edit layer data",
                                          entry.Error());
            }

            if (!layer.editingTools) {
                continue;
            }

            neighbors.Reset();
            for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
                const IntVec2 beside = key + offset;
                const usize* made = planned.Find(TerrainComponentKeys::Pack(beside));
                if (made != nullptr) {
                    // 앞에 만든 칸만 높이가 있다.
                    if (*made < index) {
                        neighbors.Take(offset,
                                       out[*made].editData.FindLayer(layer.guid)->heights.View());
                    }

                    continue;
                }

                const ObjectHandle existing = info.FindComponent(beside);
                if (existing.IsNull()) {
                    continue;
                }

                if (auto taken = ComponentOpsTakeExisting(world, existing, layer.guid, vertexCount,
                                                          offset, neighbors);
                    !taken) {
                    return ComponentOpsFailed(guid, ComponentOpsAdd,
                                              "read the heights of a neighbor component",
                                              taken.Error());
                }
            }

            if (auto filled = neighbors.Missing().Fill(quads, entry.Value()->heights.View());
                !filled) {
                return ComponentOpsFailed(guid, ComponentOpsAdd, "continue the neighbor heights",
                                          filled.Error());
            }
        }

        (void)out.TryPushBack(Move(cell));
    }

    return Result<void>::Success();
}

// 등록 전에 component 하나를 채우는 준비 단계다.
class ComponentOpsTilePrepare final : public TerrainComponentPrepare {
public:
    TerrainComponentPlacement placement;
    TerrainComponentEditData* editData = nullptr;

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        return TerrainSetupComponent(world, component, placement, Move(*editData));
    }
};

// 등록 전에 충돌 짝 하나를 채우는 준비 단계다.
class ComponentOpsCollisionPrepare final : public TerrainComponentPrepare {
public:
    IntVec2 sectionBase;

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        return TerrainSetupCollision(world, component, sectionBase);
    }
};

// 칸 하나의 component와 충돌 짝을 sink로 만들고 색인에 들었는지 본다. added에 component를 잇는다
// (자리는 미리 잡았다).
Result<void> ComponentOpsAddCell(World& world, const TerrainInfo& info, ComponentOpsCell& cell,
                                 TerrainChangeSink& sink, Array<ObjectHandle>& added) noexcept {
    const Guid& guid = info.TerrainGuid();
    const ObjectHandle owner = info.Owner();
    const int32 quads = info.ComponentSizeQuads();
    const IntVec2 base{cell.key.x * quads, cell.key.y * quads};

    ComponentOpsTilePrepare tile;
    tile.placement = {base, quads, info.SubsectionSizeQuads(), info.NumSubsections()};
    tile.editData = &cell.editData;
    auto component = sink.AddComponent(world, owner, ObjectTypeIdOf<TerrainComponent>(), tile);
    if (!component) {
        return ComponentOpsFailed(guid, ComponentOpsAdd, "create a component", component.Error());
    }

    (void)added.TryPushBack(component.Value());

    ComponentOpsCollisionPrepare collision;
    collision.sectionBase = base;
    auto pair =
        sink.AddComponent(world, owner, ObjectTypeIdOf<TerrainCollisionComponent>(), collision);
    if (!pair) {
        return ComponentOpsFailed(guid, ComponentOpsAdd, "create a collision component",
                                  pair.Error());
    }

    // 등록 hook은 거부를 로그로만 남기고 만들기는 성공한다.
    if (info.FindComponent(cell.key) != component.Value() ||
        info.FindCollisionComponent(cell.key) != pair.Value()) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} component at ({X}, {Y}) was created but the terrain index "
                   "did not accept it",
                   guid, cell.key.x, cell.key.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 편집 소스가 쥔 평면 byte다(기록 예산 셈).
usize ComponentOpsDataBytes(const TerrainComponentEditData& data) noexcept {
    const TerrainMergedData& merged = data.merged;
    usize bytes =
        merged.heights.Size() * sizeof(uint16) + merged.normalX.Size() + merged.normalY.Size();
    for (const TerrainMergedWeights& weights : merged.weights) {
        bytes += weights.weights.Size();
    }

    for (const TerrainEditLayerData& layer : data.layers) {
        bytes += TerrainLayerOpsEntryBytes(layer);
    }

    return bytes;
}

// 지우기가 바꾸기 전에 모으는 값이다.
struct ComponentOpsRemoval {
    // 지울 component와 충돌 짝이다.
    Array<ObjectHandle> doomed{TerrainAllocator()};
    // 지운 뒤 높이를 다시 합칠 이웃이다.
    Array<ObjectHandle> neighbors{TerrainAllocator()};
    usize bytes = 0;
};

// 지울 것과 남을 이웃을 모은다. 바꾸지 않는다.
Result<void> ComponentOpsPlanRemoval(World& world, const TerrainInfo& info,
                                     Span<const ObjectHandle> components,
                                     ComponentOpsRemoval& out) noexcept {
    HashSet<ObjectHandle> listed(TerrainAllocator());
    HashSet<ObjectHandle> beside(TerrainAllocator());
    for (const ObjectHandle component : components) {
        if (!info.ComponentKey(component).HasValue()) {
            return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsRemove,
                                      "a listed object is not a component of this terrain");
        }

        if (listed.Contains(component)) {
            return ComponentOpsRefuse(info.TerrainGuid(), ComponentOpsRemove,
                                      "the same component is listed twice");
        }

        if (auto noted = listed.Add(component); !noted) {
            return Result<void>::Failure(noted.Error());
        }
    }

    for (const ObjectHandle component : components) {
        const IntVec2 key = *info.ComponentKey(component);
        if (auto pushed = out.doomed.TryPushBack(component); !pushed) {
            return pushed;
        }

        if (const ObjectHandle pair = info.FindCollisionComponent(key); !pair.IsNull()) {
            if (auto pushed = out.doomed.TryPushBack(pair); !pushed) {
                return pushed;
            }
        }

        auto bytes = world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
            return value.EditData() != nullptr ? ComponentOpsDataBytes(*value.EditData())
                                               : usize{0};
        });
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        out.bytes += bytes.Value();
        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            const ObjectHandle neighbor = info.FindComponent(key + offset);
            if (neighbor.IsNull() || listed.Contains(neighbor) || beside.Contains(neighbor)) {
                continue;
            }

            if (auto noted = beside.Add(neighbor); !noted) {
                return Result<void>::Failure(noted.Error());
            }

            if (auto pushed = out.neighbors.TryPushBack(neighbor); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AddTerrainComponents(World& world, const Guid& terrainGuid, Span<const IntVec2> keys,
                                  TerrainChangeSink& sink, Array<ObjectHandle>& added) noexcept {
    added.Clear();
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr || info->Owner().IsNull()) {
        return ComponentOpsRefuse(terrainGuid, ComponentOpsAdd,
                                  "the world has no loaded owner of this terrain");
    }

    if (keys.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto checked = ComponentOpsCheckBounds(*info, keys); !checked) {
        return checked;
    }

    Array<IntVec2> order(TerrainAllocator());
    HashMap<uint64, usize> planned(TerrainAllocator());
    if (auto made = ComponentOpsPlan(*info, keys, order, planned); !made) {
        // 거부는 이미 알렸다.
        return made.Error() == ErrorCode::InvalidArgument
                   ? Result<void>::Failure(made.Error())
                   : ComponentOpsFailed(terrainGuid, ComponentOpsAdd, "list the new cells",
                                        made.Error());
    }

    if (order.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<ComponentOpsLayer> layers(TerrainAllocator());
    if (auto read = ComponentOpsReadLayers(world, info->Owner(), layers); !read) {
        return ComponentOpsFailed(terrainGuid, ComponentOpsAdd, "read the edit layers",
                                  read.Error());
    }

    Array<ComponentOpsCell> cells(TerrainAllocator());
    if (auto built =
            ComponentOpsBuildCells(world, *info, order.View(), planned, layers.View(), cells);
        !built) {
        return built;
    }

    if (auto reserved = added.TryReserve(cells.Size()); !reserved) {
        return ComponentOpsFailed(terrainGuid, ComponentOpsAdd, "reserve the result",
                                  reserved.Error());
    }

    for (ComponentOpsCell& cell : cells) {
        if (auto made = ComponentOpsAddCell(world, *info, cell, sink, added); !made) {
            return made;
        }
    }

    for (const ObjectHandle component : added) {
        if (auto requested = subsystem->RequestMerge(
                terrainGuid, component, TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
            !requested) {
            return ComponentOpsFailed(terrainGuid, ComponentOpsAdd,
                                      "request the merge of a new component", requested.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> RemoveTerrainComponents(World& world, const Guid& terrainGuid,
                                     Span<const ObjectHandle> components,
                                     TerrainChangeSink& sink) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return ComponentOpsRefuse(terrainGuid, ComponentOpsRemove, "the world has no such terrain");
    }

    if (components.IsEmpty()) {
        return Result<void>::Success();
    }

    ComponentOpsRemoval removal;
    if (auto planned = ComponentOpsPlanRemoval(world, *info, components, removal); !planned) {
        return planned.Error() == ErrorCode::InvalidArgument
                   ? Result<void>::Failure(planned.Error())
                   : ComponentOpsFailed(terrainGuid, ComponentOpsRemove, "list the components",
                                        planned.Error());
    }

    if (auto destroyed = sink.DestroyComponents(world, removal.doomed.View()); !destroyed) {
        return ComponentOpsFailed(terrainGuid, ComponentOpsRemove, "destroy the components",
                                  destroyed.Error());
    }

    if (removal.bytes > sink.SnapshotBudgetBytes()) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain}: the {Count} deleted components hold {Bytes} bytes of edit "
                     "data, more than the undo history keeps ({Budget} bytes); the deletion cannot "
                     "be undone",
                     terrainGuid, components.Size(), removal.bytes, sink.SnapshotBudgetBytes());
    }

    for (const ObjectHandle neighbor : removal.neighbors) {
        if (auto requested =
                subsystem->RequestMerge(terrainGuid, neighbor, TerrainMergeKind::Heightmap);
            !requested) {
            return ComponentOpsFailed(terrainGuid, ComponentOpsRemove,
                                      "request the merge of a remaining neighbor",
                                      requested.Error());
        }
    }

    return Result<void>::Success();
}

IntRect TerrainComponentBrushKeys(const Vec2d& position, int32 componentSizeQuads,
                                  int32 size) noexcept {
    if (componentSizeQuads < 1 || size < 1) {
        return IntRect{};
    }

    const double offset = static_cast<double>(size - 1) / ComponentOpsBrushCenterDivisor;
    const double quads = static_cast<double>(componentSizeQuads);
    const double x = platform::PlatformMath::Floor(position.x / quads - offset);
    const double y = platform::PlatformMath::Floor(position.y / quads - offset);
    constexpr double Lowest = static_cast<double>(NumericLimits<int32>::Min());
    const double highest =
        static_cast<double>(NumericLimits<int32>::Max()) - static_cast<double>(size);
    // NaN도 여기서 걸린다.
    if (!(x >= Lowest && x <= highest && y >= Lowest && y <= highest)) {
        return IntRect{};
    }

    const IntVec2 first{static_cast<int32>(x), static_cast<int32>(y)};
    return IntRect{first, IntVec2{first.x + size, first.y + size}};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
