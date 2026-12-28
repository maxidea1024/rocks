// component의 칠 layer 허용 목록(Docs/Design/Terrain 8.10.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainLayerAllowListKeep.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

bool AllowListHas(const TerrainComponent& component, const AssetId& layerInfo) noexcept {
    for (const SoftObjectRef<TerrainLayerInfo>& entry : component.layerAllowList) {
        if (entry.asset == layerInfo) {
            return true;
        }
    }

    return false;
}

// edit layer layerGuid에 layerInfo의 평면이 있는지다.
bool AllowListPainted(const TerrainComponent& component, const Guid& layerGuid,
                      const AssetId& layerInfo) noexcept {
    const TerrainComponentEditData* data = component.EditData();
    const TerrainEditLayerData* layer = data != nullptr ? data->FindLayer(layerGuid) : nullptr;
    return layer != nullptr && layer->FindWeights(layerInfo) != nullptr;
}

bool AllowListShows(const TerrainComponent& component, const AssetId& layerInfo) noexcept {
    const TerrainComponentEditData* data = component.EditData();
    if (data == nullptr) {
        return false;
    }

    for (const auto& merged : data->merged.weights) {
        if (merged.layerInfo == layerInfo) {
            return true;
        }
    }

    return false;
}

// layerAllowList의 필드 id다. 생성 스키마에서 한 번 찾는다. 이름이 바뀌어 없으면 0이다.
const Guid& AllowListField() noexcept {
    static const Guid field = []() noexcept {
        for (const FieldSchema& schema : GeneratedType<TerrainComponent>::Schema().fields) {
            if (StringView(schema.name.Data(), schema.name.Size()) ==
                StringView("layerAllowList")) {
                return schema.id;
            }
        }

        return Guid{};
    }();
    return field;
}

struct AllowListChange {
    World* world = nullptr;
    const AssetId* layerInfo = nullptr;
    bool isAllowed = false;
};

EditWrite AllowListWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& change = *static_cast<const AllowListChange*>(user);
    World& world = *change.world;
    EditWrite result;
    // 바꿀 자리들이다. 손으로 같은 항목을 두 번 넣었을 수 있어 뺄 때는 모두 뺀다.
    Array<uint32> places(TerrainAllocator());
    auto found = world.With<TerrainComponent>(
        object, [&](TerrainComponent& component) noexcept -> Result<void> {
            const auto& list = component.layerAllowList;
            if (change.isAllowed) {
                return places.TryPushBack(static_cast<uint32>(list.Size()));
            }

            for (usize index = list.Size(); index > 0; --index) {
                if (list[index - 1].asset == *change.layerInfo) {
                    if (auto added = places.TryPushBack(static_cast<uint32>(index - 1)); !added) {
                        return added;
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!found) {
        result.error = found.Error();
        return result;
    }

    for (const uint32 place : places) {
        const PathStep steps[] = {{AllowListField(), place, PathSelector::Index}};
        const PropertyPath path{Span<const PathStep>(steps)};
        Result<void> written = Result<void>::Success();
        if (change.isAllowed) {
            FieldValue value(TerrainAllocator());
            value.kind = ValueKind::SoftObjectReference;
            value.guid = change.layerInfo->value;
            written = PathInsertElement(world.Objects(), world.Access(), object, path, &value);
        } else {
            written = PathRemoveElement(world.Objects(), world.Access(), object, path);
        }

        if (!written) {
            result.error = written.Error();
            result.state = result.changed ? EditWriteState::Partial : EditWriteState::NotWritten;
            return result;
        }

        result.changed = true;
    }

    result.state = EditWriteState::Written;
    return result;
}

// objects(목록이 바뀌는 것만 있다)의 목록을 편집 한 번으로 바꾼다.
Result<void> AllowListEdit(World& world, const Guid& terrainGuid, Span<const ObjectHandle> objects,
                           const AssetId& layerInfo, bool isAllowed) noexcept {
    if (objects.IsEmpty()) {
        return Result<void>::Success();
    }

    ErrorCode error = ErrorCode::InvalidArgument;
    if (AllowListField() != Guid{}) {
        AllowListChange change;
        change.world = &world;
        change.layerInfo = &layerInfo;
        change.isAllowed = isAllowed;
        const PathStep steps[] = {{AllowListField()}};
        const EditItem items[] = {
            {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
        const EditRequest request{
            .objects = objects, .items = Span<const EditItem>(items), .origin = EditOrigin::Tool};
        auto edited =
            EditObjects(world.Objects(), world.Access(), request, &AllowListWrite, &change);
        if (edited && edited.Value().failed == 0 && edited.Value().partial == 0) {
            return Result<void>::Success();
        }

        error = edited ? edited.Value().firstError : edited.Error();
    }

    Log::Error(LogTerrainTools,
               "Terrain {Terrain} could not change the layer allow list of its components: {Error}",
               terrainGuid, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

ErrorCode AllowListFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} layer allow list change could not {What}: {Error}", terrain, what,
               ErrorCodeName(error));
    return error;
}

// components에서 edit layer에 칠한 layerInfo를 지운다. keys는 그 칸들이고 vertices는 칸들을 덮는다.
Result<void> AllowListErase(World& world, const Guid& terrainGuid, Span<const IntVec2> keys,
                            const TerrainVertexRect& vertices, const Guid& layerGuid,
                            const AssetId& layerInfo, TerrainChangeSink& sink) noexcept {
    IntRect changed;
    {
        auto opened = TerrainWorldEdit::Open(world, terrainGuid, vertices, sink);
        if (!opened) {
            return Result<void>::Failure(
                AllowListFailed(terrainGuid, "open the terrain", opened.Error()));
        }

        TerrainWorldEdit& edit = opened.Value();
        const int32 quads = edit.ComponentSizeQuads();
        const usize side = static_cast<usize>(quads) + 1;
        Array<uint8> none(TerrainAllocator());
        if (auto resized = none.TryResize(side * side); !resized) {
            return resized;
        }

        for (uint8& weight : none) {
            weight = 0;
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            const IntVec2 key = edit.ComponentKey(index);
            const TerrainEditLayerData* layer = edit.EditData(index).FindLayer(layerGuid);
            bool isChosen = false;
            for (const IntVec2& chosen : keys) {
                isChosen = isChosen || chosen == key;
            }

            if (!isChosen || layer == nullptr || layer->FindWeights(layerInfo) == nullptr) {
                continue;
            }

            // 이웃이 함께 가진 경계의 정점도 0이 된다. 경계에서 값이 갈라지지 않는다.
            const IntVec2 low(key.x * quads, key.y * quads);
            const TerrainVertexRect rect{low, IntVec2(low.x + quads, low.y + quads)};
            if (auto written = edit.Data().WriteWeights(layerGuid, layerInfo, rect, none.View());
                !written) {
                return Result<void>::Failure(
                    AllowListFailed(terrainGuid, "erase the layer", written.Error()));
            }

            TerrainStrokeValues::Include(changed, rect.min);
            TerrainStrokeValues::Include(changed, rect.max);
        }
    }

    if (changed.IsEmpty()) {
        return Result<void>::Success();
    }

    auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid, changed,
                                                        TerrainMergeKind::Weightmap);
    return requested
               ? Move(requested)
               : Result<void>::Failure(AllowListFailed(
                     terrainGuid, "request the merge of a changed component", requested.Error()));
}

const TerrainInfo* AllowListInfo(World& world, const Guid& terrainGuid) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    return subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
}

// rect의 정점을 가진 component마다 visit(component, value)을 부르고, 참이면 out에 더한다.
template <class Visitor>
Result<void> AllowListCollect(World& world, const Guid& terrainGuid, const IntRect& rect,
                              Array<ObjectHandle>& out, Visitor&& visit) noexcept {
    const TerrainInfo* info = AllowListInfo(world, terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TerrainVertexRect vertices = TerrainSculptAccess::Inclusive(rect);
    const int32 quads = info->ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey(vertices, quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            const ObjectHandle component = info->FindComponent(IntVec2(x, y));
            if (component.IsNull()) {
                continue;
            }

            auto wanted =
                world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                    return visit(component, value);
                });
            if (!wanted) {
                return Result<void>::Failure(wanted.Error());
            }

            if (!wanted.Value()) {
                continue;
            }

            if (auto kept = out.TryPushBack(component); !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

bool IsTerrainLayerAllowed(const TerrainComponent& component, const AssetId& layerInfo) noexcept {
    return AllowListHas(component, layerInfo) || AllowListShows(component, layerInfo);
}

Result<usize> ChangeTerrainLayerAllowList(World& world, const Guid& terrainGuid,
                                          Span<const ObjectHandle> components,
                                          const AssetId& layerInfo, bool isAllowed,
                                          const Guid& layerGuid, TerrainChangeSink& sink) noexcept {
    using ChangeResult = Result<usize>;
    if (layerInfo.IsNull()) {
        return ChangeResult::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainInfo* info = AllowListInfo(world, terrainGuid);
    if (info == nullptr) {
        return ChangeResult::Failure(ErrorCode::NotFound);
    }

    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return ChangeResult::Failure(entered.Error());
    }

    if (!isAllowed) {
        if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layerGuid); !checked) {
            return ChangeResult::Failure(checked.Error());
        }
    }

    const int32 quads = info->ComponentSizeQuads();
    Array<ObjectHandle> changing(TerrainAllocator());
    Array<IntVec2> keys(TerrainAllocator());
    IntRect vertices;
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            return ChangeResult::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = keys.TryPushBack(*key); !added) {
            return ChangeResult::Failure(added.Error());
        }

        const IntVec2 low(key->x * quads, key->y * quads);
        TerrainStrokeValues::Include(vertices, low);
        TerrainStrokeValues::Include(vertices, IntVec2(low.x + quads, low.y + quads));
        auto listed =
            world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                return AllowListHas(value, layerInfo);
            });
        if (!listed) {
            return ChangeResult::Failure(listed.Error());
        }

        if (listed.Value() == isAllowed || changing.Contains(component)) {
            continue;
        }

        if (auto added = changing.TryPushBack(component); !added) {
            return ChangeResult::Failure(added.Error());
        }
    }

    if (!isAllowed && !keys.IsEmpty()) {
        if (auto erased = AllowListErase(world, terrainGuid, keys.View(),
                                         TerrainSculptAccess::Inclusive(vertices), layerGuid,
                                         layerInfo, sink);
            !erased) {
            return ChangeResult::Failure(erased.Error());
        }
    }

    if (auto edited = AllowListEdit(world, terrainGuid, changing.View(), layerInfo, isAllowed);
        !edited) {
        return ChangeResult::Failure(edited.Error());
    }

    return ChangeResult::Success(changing.Size());
}

Result<void> KeepTerrainLayerAllowed(World& world, const Guid& terrainGuid, const IntRect& changed,
                                     const Guid& layerGuid, const AssetId& layerInfo,
                                     Span<const ObjectHandle> painted) noexcept {
    const auto wasPainted = [painted](ObjectHandle component) noexcept {
        for (const ObjectHandle& entry : painted) {
            if (entry == component) {
                return true;
            }
        }

        return false;
    };
    Array<ObjectHandle> added(TerrainAllocator());
    auto collected =
        AllowListCollect(world, terrainGuid, changed, added,
                         [&](ObjectHandle component, const TerrainComponent& value) noexcept {
                             return !AllowListHas(value, layerInfo) &&
                                    (wasPainted(component) || AllowListShows(value, layerInfo) ||
                                     AllowListPainted(value, layerGuid, layerInfo));
                         });
    if (!collected) {
        return collected;
    }

    return AllowListEdit(world, terrainGuid, added.View(), layerInfo, true);
}

Result<void> FindTerrainLayerPainted(World& world, const Guid& terrainGuid, const IntRect& rect,
                                     const Guid& layerGuid, const AssetId& layerInfo,
                                     Array<ObjectHandle>& out) noexcept {
    return AllowListCollect(world, terrainGuid, rect, out,
                            [&](ObjectHandle, const TerrainComponent& value) noexcept {
                                return AllowListPainted(value, layerGuid, layerInfo);
                            });
}

Result<void> ReplaceTerrainLayerAllowed(World& world, const Guid& terrainGuid, const AssetId& from,
                                        const AssetId& to) noexcept {
    const TerrainInfo* info = AllowListInfo(world, terrainGuid);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    Array<ObjectHandle> removed(TerrainAllocator());
    Array<ObjectHandle> added(TerrainAllocator());
    for (const ObjectHandle component : components) {
        auto changed = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                if (!AllowListHas(value, from)) {
                    return Result<void>::Success();
                }

                if (auto kept = removed.TryPushBack(component); !kept) {
                    return kept;
                }

                return to.IsNull() || AllowListHas(value, to) ? Result<void>::Success()
                                                              : added.TryPushBack(component);
            });
        if (!changed) {
            return changed;
        }
    }

    if (auto edited = AllowListEdit(world, terrainGuid, removed.View(), from, false); !edited) {
        return edited;
    }

    return AllowListEdit(world, terrainGuid, added.View(), to, true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
