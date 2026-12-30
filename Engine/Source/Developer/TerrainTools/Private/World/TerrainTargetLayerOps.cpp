// 지형의 칠 layer 목록 조작(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"
#include "TerrainLayerAllowListKeep.h"
#include "TerrainTargetLayerOrderKeep.h"
#include "TerrainWeightPlaneOps.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TargetLayerNamePrefix("Layer_");

using TargetLayerList = Array<TerrainCreateTargetLayer>;

// targetLayers의 필드 id다. 생성 스키마에서 한 번 찾는다. 이름이 바뀌어 없으면 0이다.
const Guid& TargetLayerField() noexcept {
    static const Guid field = []() noexcept {
        for (const FieldSchema& schema : GeneratedType<TerrainProxy>::Schema().fields) {
            if (StringView(schema.name.Data(), schema.name.Size()) == StringView("targetLayers")) {
                return schema.id;
            }
        }

        return Guid{};
    }();
    return field;
}

// 지형 주인의 목록을 읽는다(목록 순서).
Result<void> TargetLayerRead(World& world, ObjectHandle terrain, TerrainLayerOpsStack& stack,
                             TargetLayerList& out) noexcept {
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return read;
    }

    return world.With<TerrainProxy>(terrain, [&](TerrainProxy& owner) noexcept -> Result<void> {
        if (auto reserved = out.TryReserve(owner.targetLayers.Count()); !reserved) {
            return reserved;
        }

        owner.targetLayers.ForEach(
            [&](const Name& name, const TerrainTargetLayerSettings& settings) noexcept {
                (void)out.TryPushBack({name, settings.layerInfo.asset}); // 자리를 확보했다
            });
        return Result<void>::Success();
    });
}

const TerrainCreateTargetLayer* TargetLayerFind(Span<const TerrainCreateTargetLayer> list,
                                                Name name) noexcept {
    for (const TerrainCreateTargetLayer& layer : list) {
        if (layer.name == name) {
            return &layer;
        }
    }

    return nullptr;
}

// 구멍 layer의 이름이다. pool에 아직 없으면 None이다(그 이름의 칠 layer도 없다).
Result<Name> TargetLayerHoleName(World& world) noexcept {
    const NamePool* pool = world.Objects().Names();
    if (pool == nullptr) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    auto found = pool->TryFind(EngineTerrainHoleLayerName);
    if (!found && found.Error() == ErrorCode::NotFound) {
        return Result<Name>::Success(Name{});
    }

    return found;
}

// name을 새 이름으로 쓸 수 없는 까닭이다. current는 이름을 바꾸는 layer다.
TerrainTargetLayerRefusal TargetLayerNameRefusal(Span<const TerrainCreateTargetLayer> list,
                                                 Name hole, Name name, Name current) noexcept {
    if (name.IsNone()) {
        return TerrainTargetLayerRefusal::EmptyName;
    }

    if (name == hole) {
        return TerrainTargetLayerRefusal::ReservedName;
    }

    return name != current && TargetLayerFind(list, name) != nullptr
               ? TerrainTargetLayerRefusal::NameExists
               : TerrainTargetLayerRefusal::None;
}

// layerInfo를 owner(이름)의 layer info로 쓸 수 없는 까닭이다.
TerrainTargetLayerRefusal TargetLayerInfoRefusal(Span<const TerrainCreateTargetLayer> list,
                                                 const AssetId& layerInfo, Name owner) noexcept {
    if (layerInfo.IsNull()) {
        return TerrainTargetLayerRefusal::None;
    }

    if (layerInfo == EngineTerrainHoleLayerId) {
        return TerrainTargetLayerRefusal::ReservedLayerInfo;
    }

    for (const TerrainCreateTargetLayer& layer : list) {
        if (layer.layerInfo == layerInfo && layer.name != owner) {
            return TerrainTargetLayerRefusal::LayerInfoInUse;
        }
    }

    return TerrainTargetLayerRefusal::None;
}

StringView TargetLayerReason(TerrainTargetLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainTargetLayerRefusal::None:
        break;
    case TerrainTargetLayerRefusal::EmptyName:
        return "Target layer name cannot be empty";
    case TerrainTargetLayerRefusal::ReservedName:
        return "This target layer name is reserved for internal usage";
    case TerrainTargetLayerRefusal::NameExists:
        return "This target layer name already exists";
    case TerrainTargetLayerRefusal::ReservedLayerInfo:
        return "This layer info is reserved for terrain holes";
    case TerrainTargetLayerRefusal::LayerInfoInUse:
        return "This layer info is already used by another target layer";
    }

    return "Unknown reason";
}

// 거부를 알린다: Warning 하나와 InvalidArgument.
ErrorCode TargetLayerRefuse(World& world, const Guid& terrain, StringView operation, Name name,
                            TerrainTargetLayerRefusal refusal) noexcept {
    NameLease holder;
    Log::Warning(LogTerrainTools,
                 "Terrain {Terrain} target layer '{Layer}' {Operation} was refused: {Reason}",
                 terrain, TerrainLayerOpsNameText(world, name, holder), operation,
                 TargetLayerReason(refusal));
    return ErrorCode::InvalidArgument;
}

// 목록 쓰기 하나다. 콜백이 write를 목록에 적용한다. write는 실패하면 목록을 그대로 둔다.
using TargetLayerMap = decltype(TerrainProxy::targetLayers);

struct TargetLayerWrite {
    World* world = nullptr;
    void* user = nullptr;
    Result<void> (*write)(void* user, TargetLayerMap& map) noexcept = nullptr;
};

EditWrite TargetLayerWriteList(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& change = *static_cast<const TargetLayerWrite*>(user);
    EditWrite result;
    auto written = change.world->With<TerrainProxy>(object, [&](TerrainProxy& owner) noexcept {
        return change.write(change.user, owner.targetLayers);
    });
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 지금 목록을 바꿀 수 있는지다: 진행 중 편집은 Busy, 타입 hook의 거부는 Unsupported와 Warning이다.
// 칠을 바꾸기 전에 불러, 목록에서 거부되어 칠만 바뀐 채 남지 않게 한다.
Result<void> TargetLayerCheckEdit(World& world, ObjectHandle terrain, const Guid& terrainGuid,
                                  StringView operation) noexcept {
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return entered;
    }

    const PathStep steps[] = {{TargetLayerField()}};
    const ObjectHandle objects[] = {terrain};
    auto refused =
        CanEditTargets(world.Objects(), world.Access(), Span<const ObjectHandle>(objects),
                       PropertyPath{Span<const PathStep>(steps)}, EditOrigin::Tool);
    if (!refused) {
        return Result<void>::Failure(refused.Error());
    }

    if (refused.Value() != NoTargetIndex) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} refuses to change its target layer list ({Operation})",
                     terrainGuid, operation);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

// 목록을 편집 한 번으로 바꾼다. 실패는 원인을 적은 Error다.
template <class Change>
Result<void> TargetLayerEdit(World& world, ObjectHandle terrain, const Guid& terrainGuid,
                             StringView operation, Change& change) noexcept {
    ErrorCode error = ErrorCode::InvalidArgument;
    if (TargetLayerField() != Guid{}) {
        TargetLayerWrite write;
        write.world = &world;
        write.user = &change;
        write.write = [](void* user, TargetLayerMap& map) noexcept -> Result<void> {
            return (*static_cast<Change*>(user))(map);
        };
        const PathStep steps[] = {{TargetLayerField()}};
        const EditItem items[] = {
            {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
        const ObjectHandle objects[] = {terrain};
        const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                                  .items = Span<const EditItem>(items),
                                  .origin = EditOrigin::Tool};
        auto edited =
            EditObjects(world.Objects(), world.Access(), request, &TargetLayerWriteList, &write);
        if (edited && edited.Value().failed == 0 && edited.Value().partial == 0) {
            return Result<void>::Success();
        }

        error = edited ? edited.Value().firstError : edited.Error();
    }

    Log::Error(LogTerrainTools,
               "Terrain {Terrain} target layer {Operation} could not change the layer list: "
               "{Error}",
               terrainGuid, operation, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// edit layer가 layerInfo를 빼기로 섞는지다.
Result<bool> TargetLayerIsSubtractive(World& world, ObjectHandle editLayer,
                                      const AssetId& layerInfo) noexcept {
    return world.With<TerrainEditLayer>(editLayer, [&](TerrainEditLayer& layer) noexcept {
        for (const SoftObjectRef<TerrainLayerInfo>& entry : layer.subtractiveLayers) {
            if (entry.asset == layerInfo) {
                return true;
            }
        }

        return false;
    });
}

// edit layer 하나에 두 layer info의 weight 평면이 있는지다.
struct TargetLayerPainted {
    bool hasFrom = false;
    bool hasTo = false;
};

// 옮기기 전에 edit layer마다 어느 쪽이 칠해졌는지 센다(stack.guids 차례).
Result<void> TargetLayerFindPainted(World& world, const TerrainLayerOpsStack& stack,
                                    const AssetId& from, const AssetId& to, TerrainChangeSink& sink,
                                    StringView operation, Array<TargetLayerPainted>& out) noexcept {
    if (auto sized = out.TryResize(stack.layers.Size()); !sized) {
        return sized;
    }

    auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    TerrainWorldEdit& edit = opened.Value();
    for (usize component = 0; component < edit.ComponentCount(); ++component) {
        const TerrainComponentEditData& data = edit.EditData(component);
        for (usize layer = 0; layer < data.layers.Size(); ++layer) {
            out[layer].hasFrom = out[layer].hasFrom || data.layers[layer].FindWeights(from);
            out[layer].hasTo =
                out[layer].hasTo || (!to.IsNull() && data.layers[layer].FindWeights(to));
        }
    }

    return Result<void>::Success();
}

// from의 칠을 to로 옮긴다(null이면 지운다): weight 평면, 빼기 표시, 허용 목록. edit layer에 to의
// 칠이 없었으면 빼기 표시는 from의 것이다. to에 앞서 남은 표시가 옮긴 칠의 부호를 바꾸지 않는다. 둘
// 다 칠했으면 한 평면이 되므로 어느 쪽이든 빼기면 빼기다(UE ReplaceLayer).
Result<void> TargetLayerMovePaint(World& world, ObjectHandle terrain,
                                  const TerrainLayerOpsStack& stack, const AssetId& from,
                                  const AssetId& to, TerrainChangeSink& sink,
                                  StringView operation) noexcept {
    Array<TargetLayerPainted> painted(TerrainAllocator());
    if (auto found = TargetLayerFindPainted(world, stack, from, to, sink, operation, painted);
        !found) {
        return found;
    }

    if (auto moved = TerrainMoveWeightPlanes(world, stack, from, to, sink, operation); !moved) {
        return Result<void>::Failure(moved.Error());
    }

    for (usize index = 0; index < stack.layers.Size(); ++index) {
        auto fromMarked = TargetLayerIsSubtractive(world, stack.layers[index], from);
        if (!fromMarked) {
            return Result<void>::Failure(fromMarked.Error());
        }

        const Guid& layer = stack.guids[index];
        const bool isMarked = fromMarked.Value();
        if (isMarked) {
            if (auto cleared = SetTerrainEditLayerSubtractive(world, terrain, layer, from, false);
                !cleared) {
                return Result<void>::Failure(cleared.Error());
            }
        }

        // from이 이 edit layer에 남긴 것이 없으면 to의 표시도 그대로다.
        if (to.IsNull() || (!isMarked && (painted[index].hasTo || !painted[index].hasFrom))) {
            continue;
        }

        // 이미 그 값이면 아무것도 하지 않는다.
        if (auto marked = SetTerrainEditLayerSubtractive(world, terrain, layer, to, isMarked);
            !marked) {
            return Result<void>::Failure(marked.Error());
        }
    }

    return ReplaceTerrainLayerAllowed(world, stack.terrainGuid, from, to);
}

} // namespace

Result<TerrainTargetLayerRefusal> CheckTerrainTargetLayerName(World& world, ObjectHandle terrain,
                                                              StringView text,
                                                              Name current) noexcept {
    using CheckResult = Result<TerrainTargetLayerRefusal>;
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return CheckResult::Failure(read.Error());
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return CheckResult::Failure(hole.Error());
    }

    auto name = world.Objects().Names()->TryFind(text);
    if (!name) {
        // pool에 없는 이름은 어느 layer도 쓰지 않는다. 구멍 이름도 아직 없을 수 있어 글자로 견준다.
        if (name.Error() != ErrorCode::NotFound) {
            return CheckResult::Failure(name.Error());
        }

        return CheckResult::Success(EqualsIgnoringAsciiCase(text, EngineTerrainHoleLayerName)
                                        ? TerrainTargetLayerRefusal::ReservedName
                                        : TerrainTargetLayerRefusal::None);
    }

    return CheckResult::Success(
        TargetLayerNameRefusal(list.View(), hole.Value(), name.Value(), current));
}

Result<TerrainTargetLayerRefusal> CheckTerrainTargetLayerInfo(World& world, ObjectHandle terrain,
                                                              Name name,
                                                              const AssetId& layerInfo) noexcept {
    using CheckResult = Result<TerrainTargetLayerRefusal>;
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return CheckResult::Failure(read.Error());
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return CheckResult::Failure(hole.Error());
    }

    if (TargetLayerFind(list.View(), name) == nullptr) {
        return CheckResult::Failure(ErrorCode::NotFound);
    }

    return CheckResult::Success(name == hole.Value()
                                    ? TerrainTargetLayerRefusal::ReservedName
                                    : TargetLayerInfoRefusal(list.View(), layerInfo, name));
}

Result<Name> MakeTerrainTargetLayerName(World& world, ObjectHandle terrain) noexcept {
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return Result<Name>::Failure(read.Error());
    }

    NamePool* pool = world.Objects().Names();
    if (pool == nullptr) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    // 목록보다 하나 많은 후보 안에 안 쓰는 이름이 있다.
    for (usize number = list.Size();; ++number) {
        String text(TerrainAllocator());
        if (auto made = TerrainLayerOpsNumbered(TargetLayerNamePrefix, number, text); !made) {
            return Result<Name>::Failure(made.Error());
        }

        auto name = pool->TryIntern(text.View());
        if (!name || TargetLayerFind(list.View(), name.Value()) == nullptr) {
            return name;
        }
    }
}

Result<void> AddTerrainTargetLayers(World& world, ObjectHandle terrain,
                                    Span<const TerrainCreateTargetLayer> layers) noexcept {
    constexpr StringView operation("add");
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return read;
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return Result<void>::Failure(hole.Error());
    }

    for (const TerrainCreateTargetLayer& layer : layers) {
        TerrainTargetLayerRefusal refusal =
            TargetLayerNameRefusal(list.View(), hole.Value(), layer.name, Name{});
        if (refusal == TerrainTargetLayerRefusal::None) {
            refusal = TargetLayerInfoRefusal(list.View(), layer.layerInfo, layer.name);
        }

        if (refusal != TerrainTargetLayerRefusal::None) {
            return Result<void>::Failure(
                TargetLayerRefuse(world, stack.terrainGuid, operation, layer.name, refusal));
        }

        if (auto listed = list.TryPushBack(layer); !listed) {
            return listed;
        }
    }

    if (auto editable = TargetLayerCheckEdit(world, terrain, stack.terrainGuid, operation);
        !editable || layers.IsEmpty()) {
        return editable;
    }

    auto write = [&](TargetLayerMap& map) noexcept -> Result<void> {
        if (auto reserved = map.Reserve(map.Count() + layers.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < layers.Size(); ++index) {
            TerrainTargetLayerSettings settings(map.GetAllocator());
            auto assigned = settings.layerInfo.TryAssign(layers[index].layerInfo, StringView());
            if (assigned) {
                auto inserted = map.Insert(layers[index].name, Move(settings));
                assigned =
                    inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
            }

            if (!assigned) {
                for (usize made = 0; made < index; ++made) {
                    (void)map.Erase(layers[made].name);
                }

                return assigned;
            }
        }

        return Result<void>::Success();
    };
    return TargetLayerEdit(world, terrain, stack.terrainGuid, operation, write);
}

Result<void> RemoveTerrainTargetLayer(World& world, ObjectHandle terrain, Name name,
                                      TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("removal");
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return read;
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return Result<void>::Failure(hole.Error());
    }

    const TerrainCreateTargetLayer* found = TargetLayerFind(list.View(), name);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (name == hole.Value()) {
        return Result<void>::Failure(TargetLayerRefuse(world, stack.terrainGuid, operation, name,
                                                       TerrainTargetLayerRefusal::ReservedName));
    }

    if (auto editable = TargetLayerCheckEdit(world, terrain, stack.terrainGuid, operation);
        !editable) {
        return editable;
    }

    const AssetId layerInfo = found->layerInfo;
    const bool isShared =
        TargetLayerInfoRefusal(list.View(), layerInfo, name) != TerrainTargetLayerRefusal::None;
    if (!layerInfo.IsNull() && !isShared) {
        if (auto erased = TargetLayerMovePaint(world, terrain, stack, layerInfo, AssetId{}, sink,
                                               "target layer removal");
            !erased) {
            return erased;
        }
    }

    auto write = [&](TargetLayerMap& map) noexcept -> Result<void> {
        return map.Erase(name) ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::NotFound);
    };
    if (auto edited = TargetLayerEdit(world, terrain, stack.terrainGuid, operation, write);
        !edited) {
        return edited;
    }

    return ReplaceTerrainTargetLayerOrdered(world, terrain, name, Name{});
}

Result<bool> SetTerrainTargetLayerInfo(World& world, ObjectHandle terrain, Name name,
                                       const AssetId& layerInfo, TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("layer info change");
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return Result<bool>::Failure(read.Error());
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return Result<bool>::Failure(hole.Error());
    }

    const TerrainCreateTargetLayer* found = TargetLayerFind(list.View(), name);
    if (found == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const TerrainTargetLayerRefusal refusal =
        name == hole.Value() ? TerrainTargetLayerRefusal::ReservedName
                             : TargetLayerInfoRefusal(list.View(), layerInfo, name);
    if (refusal != TerrainTargetLayerRefusal::None) {
        return Result<bool>::Failure(
            TargetLayerRefuse(world, stack.terrainGuid, operation, name, refusal));
    }

    if (auto editable = TargetLayerCheckEdit(world, terrain, stack.terrainGuid, operation);
        !editable) {
        return Result<bool>::Failure(editable.Error());
    }

    const AssetId previous = found->layerInfo;
    if (previous == layerInfo) {
        return Result<bool>::Success(false);
    }

    // 다른 layer와 함께 쓰던 것이면 칠은 그 layer의 것으로 남긴다.
    const bool isShared =
        TargetLayerInfoRefusal(list.View(), previous, name) != TerrainTargetLayerRefusal::None;
    if (!previous.IsNull() && !isShared) {
        if (auto moved = TargetLayerMovePaint(world, terrain, stack, previous, layerInfo, sink,
                                              "target layer info change");
            !moved) {
            return Result<bool>::Failure(moved.Error());
        }
    }

    auto write = [&](TargetLayerMap& map) noexcept -> Result<void> {
        TerrainTargetLayerSettings* settings = map.Find(name);
        return settings != nullptr ? settings->layerInfo.TryAssign(layerInfo, StringView())
                                   : Result<void>::Failure(ErrorCode::NotFound);
    };
    if (auto edited = TargetLayerEdit(world, terrain, stack.terrainGuid, operation, write);
        !edited) {
        return Result<bool>::Failure(edited.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> RenameTerrainTargetLayer(World& world, ObjectHandle terrain, Name name,
                                      Name newName) noexcept {
    constexpr StringView operation("rename");
    TerrainLayerOpsStack stack;
    TargetLayerList list(TerrainAllocator());
    if (auto read = TargetLayerRead(world, terrain, stack, list); !read) {
        return Result<bool>::Failure(read.Error());
    }

    auto hole = TargetLayerHoleName(world);
    if (!hole) {
        return Result<bool>::Failure(hole.Error());
    }

    if (TargetLayerFind(list.View(), name) == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const TerrainTargetLayerRefusal refusal =
        name == hole.Value() ? TerrainTargetLayerRefusal::ReservedName
                             : TargetLayerNameRefusal(list.View(), hole.Value(), newName, name);
    if (refusal != TerrainTargetLayerRefusal::None) {
        return Result<bool>::Failure(
            TargetLayerRefuse(world, stack.terrainGuid, operation, name, refusal));
    }

    if (auto editable = TargetLayerCheckEdit(world, terrain, stack.terrainGuid, operation);
        !editable) {
        return Result<bool>::Failure(editable.Error());
    }

    // 이름 토큰은 대소문자를 가리지 않는다. 같은 토큰이면 바꿀 것이 없다.
    if (name == newName) {
        return Result<bool>::Success(false);
    }

    // 자리를 지키려고 목록을 같은 순서로 다시 만든다.
    auto write = [&](TargetLayerMap& map) noexcept -> Result<void> {
        TargetLayerMap renamed(map.GetAllocator());
        if (auto reserved = renamed.Reserve(map.Count()); !reserved) {
            return reserved;
        }

        map.ForEach([&](const Name& key, TerrainTargetLayerSettings& settings) noexcept {
            const bool isRenamed = key == name;
            const bool isInserted = static_cast<bool>(
                isRenamed ? renamed.Insert(newName, TerrainTargetLayerSettings(map.GetAllocator()))
                          : renamed.Insert(key, Move(settings)));
            ROCKS_ASSERT(isInserted); // 자리를 확보했다
            (void)isInserted;
        });
        map = Move(renamed);
        return Result<void>::Success();
    };
    auto edited = TargetLayerEdit(world, terrain, stack.terrainGuid, operation, write);
    if (edited) {
        edited = ReplaceTerrainTargetLayerOrdered(world, terrain, name, newName);
    }

    if (!edited) {
        return Result<bool>::Failure(edited.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
