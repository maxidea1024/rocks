// edit layer Create·Delete(Docs/Design/Terrain 5.5절 TN2d2a3).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainEditLayerOpsShared.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// Create·Delete가 객체 이름·layer 이름에 붙이는 번호의 최대 자릿수다(usize 10진수).
constexpr usize TerrainLayerOpsMaxDigits = 20;

// 10진수 기수다.
constexpr usize TerrainLayerOpsDecimalBase = 10;

// 요청 이름이 None일 때 새 layer 이름의 base다(UE GenerateUniqueLayerName의 "Layer").
constexpr StringView TerrainLayerOpsDefaultLayerName("Layer");

// 객체 이름의 형 조각과 번호 사이 구분자다(`TerrainStandardLayer_0`).
constexpr StringView TerrainLayerOpsObjectNameSeparator("_");

// prefix 뒤에 number를 10진수로 붙인 글을 out에 쓴다(Create 이름 후보).
Result<void> TerrainLayerOpsNumbered(StringView prefix, usize number, String& out) noexcept {
    char digits[TerrainLayerOpsMaxDigits];
    usize count = 0;
    do {
        digits[TerrainLayerOpsMaxDigits - 1 - count] =
            static_cast<char>('0' + number % TerrainLayerOpsDecimalBase);
        number /= TerrainLayerOpsDecimalBase;
        ++count;
    } while (number != 0);

    if (auto assigned = out.TryAssign(prefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(StringView(digits + TerrainLayerOpsMaxDigits - count, count));
}

// 종류 입력을 본다(5.5절 TN2d2a3 "종류 입력"): 등록된 형, TerrainEditLayer 파생, 추상이 아님.
// 아니면 InvalidArgument이고 logs면(조작) 원인을 적은 Error를 남긴다(질의는 로그 없음). 형을
// 읽는 다른 오류(WrongThread 등)는 그 오류다(logs면 Error). 결과는 그 형의 lease다(이름에 쓴다).
Result<TypeLease> TerrainLayerOpsCheckKind(World& world, const TerrainLayerOpsStack& stack,
                                           TypeId kind, bool logs) noexcept {
    auto type = world.Objects().AcquireRegisteredType(world.Access(), kind);
    if (!type) {
        if (type.Error() != ErrorCode::NotFound) {
            if (logs) {
                (void)TerrainLayerOpsFailed(stack.terrainGuid, "create", "read the kind type",
                                            type.Error());
            }

            return type;
        }

        if (logs) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} cannot create an edit layer of kind {Kind}: the type is "
                       "not registered",
                       stack.terrainGuid, kind);
        }

        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    const bool editLayer = type.Value().IsA(GeneratedType<TerrainEditLayer>::Id());
    const bool abstract = HasFlag(type.Value().Schema().flags, TypeFlags::Abstract);
    if (editLayer && !abstract) {
        return type;
    }

    if (logs) {
        Log::Error(
            LogTerrainTools,
            "Terrain {Terrain} cannot create an edit layer of kind {Type}: the type {Reason}",
            stack.terrainGuid, type.Value().Name(),
            editLayer ? StringView("is abstract") : StringView("is not an edit layer type"));
    }

    return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
}

// Create 거부다(UE CreateLayer·편집 layer 목록의 만들기 단추 — MaxLayersReached, 그다음
// SingleLayerKindExists). kindCount는 그 종류(IsA) layer 수다(이유 글).
Result<TerrainEditLayerRefusal>
TerrainLayerOpsCreateRefusal(World& world, const TerrainLayerOpsStack& stack, TypeId kind,
                             const TerrainSettings& settings, usize& kindCount) noexcept {
    using RefusalResult = Result<TerrainEditLayerRefusal>;
    kindCount = 0;
    if (static_cast<int64>(stack.layers.Size()) >= static_cast<int64>(settings.maxNumberOfLayers)) {
        return RefusalResult::Success(TerrainEditLayerRefusal::MaxLayersReached);
    }

    // Rocks 형에는 기본 객체가 없으므로 그 종류인 첫 layer에 SupportsMultiple을 묻는다(5.5절).
    bool multiple = true;
    for (const ObjectHandle handle : stack.layers) {
        auto type = world.Objects().AcquireType(world.Access(), handle);
        if (!type) {
            return RefusalResult::Failure(type.Error());
        }

        if (!type.Value().IsA(kind)) {
            continue;
        }

        if (kindCount == 0) {
            auto supports = world.With<TerrainEditLayer>(
                handle, [](TerrainEditLayer& layer) noexcept { return layer.SupportsMultiple(); });
            if (!supports) {
                return RefusalResult::Failure(supports.Error());
            }

            multiple = supports.Value();
        }

        ++kindCount;
    }

    return RefusalResult::Success(multiple ? TerrainEditLayerRefusal::None
                                           : TerrainEditLayerRefusal::SingleLayerKindExists);
}

// Create 거부를 알린다(UE 만들기 단추 이유 글 — 5.5절 TN2d2a3).
Result<Guid> TerrainLayerOpsRefuseCreate(const TerrainLayerOpsStack& stack, StringView typeName,
                                         TerrainEditLayerRefusal refusal,
                                         usize kindCount) noexcept {
    if (refusal == TerrainEditLayerRefusal::MaxLayersReached) {
        Log::Warning(LogTerrainTools,
                     "Currently disabled as the max number of layers has been reached. This can "
                     "be adjusted in the terrain settings : maxNumberOfLayers (terrain {Terrain})",
                     stack.terrainGuid);
    } else if (kindCount == 1) {
        Log::Warning(LogTerrainTools,
                     "Cannot create layer of type {Type} : {Count} layer of this type already "
                     "exists and only 1 is allowed (terrain {Terrain})",
                     typeName, kindCount, stack.terrainGuid);
    } else {
        Log::Warning(LogTerrainTools,
                     "Cannot create layer of type {Type} : {Count} layers of this type already "
                     "exist and only 1 is allowed (terrain {Terrain})",
                     typeName, kindCount, stack.terrainGuid);
    }

    return Result<Guid>::Failure(ErrorCode::InvalidArgument);
}

// 주인 editLayers를 출처 Tool로 바꿀 수 있는지 본다(타입 hook — 거부는 Unsupported와 Warning).
Result<void> TerrainLayerOpsCheckOwnerEdit(World& world, ObjectHandle terrain,
                                           const TerrainLayerOpsStack& stack,
                                           StringView operation) noexcept {
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers}};
    const ObjectHandle objects[] = {terrain};
    auto refused =
        CanEditTargets(world.Objects(), world.Access(), Span<const ObjectHandle>(objects),
                       PropertyPath{Span<const PathStep>(steps)}, EditOrigin::Tool);
    if (!refused) {
        return Result<void>::Failure(refused.Error());
    }

    if (refused.Value() != NoTargetIndex) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} refuses to change its edit layer list ({Operation})",
                     stack.terrainGuid, operation);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

// name이 기존 layer 이름(Name 비교 — 대소문자 무시)과 겹치는지다.
Result<bool> TerrainLayerOpsNameTaken(World& world, const TerrainLayerOpsStack& stack,
                                      Name name) noexcept {
    for (const ObjectHandle handle : stack.layers) {
        auto facts = TerrainLayerOpsReadFacts(world, handle);
        if (!facts) {
            return Result<bool>::Failure(facts.Error());
        }

        if (facts.Value().name == name) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 새 layer 이름이다(UE GenerateUniqueLayerName — 5.5절 TN2d2a3 "이름"). pool은 World Registry의
// 이름 pool이다. 로그를 남기지 않는다(호출자가 실패 원인을 남긴다).
Result<Name> TerrainLayerOpsUniqueLayerName(World& world, const TerrainLayerOpsStack& stack,
                                            NamePool& names, Name requested) noexcept {
    if (!requested.IsNone()) {
        auto taken = TerrainLayerOpsNameTaken(world, stack, requested);
        if (!taken) {
            return Result<Name>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<Name>::Success(requested);
        }
    }

    NameLease holder;
    StringView base = TerrainLayerOpsDefaultLayerName;
    if (!requested.IsNone()) {
        auto acquired = names.Acquire(requested);
        if (!acquired) {
            return Result<Name>::Failure(acquired.Error());
        }

        holder = Move(acquired.Value());
        base = holder.View();
    }

    String candidate(TerrainAllocator());
    // 번호는 layer 수 + 1 안에서 반드시 빈다(겹치는 이름은 layer마다 하나뿐이다).
    for (usize number = 1; number <= stack.layers.Size() + 1; ++number) {
        if (auto made = TerrainLayerOpsNumbered(base, number, candidate); !made) {
            return Result<Name>::Failure(made.Error());
        }

        // pool에 없는 글이면 어느 layer도 그 이름이 아니다(찾기만 하고 pool을 늘리지 않는다).
        auto found = names.TryFind(candidate.View());
        if (found) {
            auto taken = TerrainLayerOpsNameTaken(world, stack, found.Value());
            if (!taken) {
                return Result<Name>::Failure(taken.Error());
            }

            if (taken.Value()) {
                continue;
            }
        } else if (found.Error() != ErrorCode::NotFound) {
            return Result<Name>::Failure(found.Error());
        }

        return names.TryIntern(candidate.View());
    }

    // layer 수 + 1개 후보 가운데 하나는 늘 빈다(오지 않는다).
    return Result<Name>::Failure(ErrorCode::InvalidArgument);
}

// 새 layer 객체 이름이다(`<형 조각>_<n>` — UE MakeUniqueObjectName의 클래스 이름·번호). n은
// 0부터 주인 아래 IsNameTaken이 거짓인 첫 수이고, 이름이 MaxNameComponentBytes를 넘지 않게 형
// 조각을 자른다(Component 이름과 같다).
Result<void> TerrainLayerOpsUniqueObjectName(World& world, ObjectHandle terrain,
                                             const TypeLease& type, String& out) noexcept {
    const StringView base = TerrainLayerOpsTypeBaseName(type);
    String prefix(TerrainAllocator());
    for (usize number = 0;; ++number) {
        usize digits = 1;
        for (usize rest = number / TerrainLayerOpsDecimalBase; rest != 0;
             rest /= TerrainLayerOpsDecimalBase) {
            ++digits;
        }

        // `_`와 번호 자리를 남긴다.
        const usize room = MaxNameComponentBytes - 1 - digits;
        const usize keep = base.ByteCount() < room ? base.ByteCount() : room;
        if (auto assigned = prefix.TryAssign(base.SliceBytes(0, keep)); !assigned) {
            return assigned;
        }

        if (auto appended = prefix.TryAppend(TerrainLayerOpsObjectNameSeparator); !appended) {
            return appended;
        }

        if (auto made = TerrainLayerOpsNumbered(prefix.View(), number, out); !made) {
            return made;
        }

        auto taken = world.Objects().IsNameTaken(world.Access(), terrain, out.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return Result<void>::Success();
        }
    }
}

// 중립 항목이다(높이 32768·평면 없음 — Create).
Result<TerrainEditLayerData> TerrainLayerOpsNeutralEntry(const Guid& layer,
                                                         usize vertexCount) noexcept {
    TerrainEditLayerData entry;
    entry.layerGuid = layer;
    if (auto resized = entry.heights.TryResize(vertexCount); !resized) {
        return Result<TerrainEditLayerData>::Failure(resized.Error());
    }

    for (uint16& height : entry.heights) {
        height = TerrainHeightCodec::DefaultHeight;
    }

    return Result<TerrainEditLayerData>::Success(Move(entry));
}

// sink 구조 함수로 객체 하나를 없앤다. 실패는 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsDestroy(World& world, TerrainChangeSink& sink,
                                    const TerrainLayerOpsStack& stack, StringView operation,
                                    ObjectHandle object) noexcept {
    const ObjectHandle objects[] = {object};
    auto destroyed = sink.DestroySubobjects(world, Span<const ObjectHandle>(objects));
    if (!destroyed) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} edit layer {Operation} could not destroy the edit layer "
                   "object: {Error}",
                   stack.terrainGuid, operation, ErrorCodeName(destroyed.Error()));
    }

    return destroyed;
}

// component들에서 layer 항목을 뺀다(Create 되돌림·Delete — 할당 없음). 첫 실패를 돌려주고 남은
// component도 계속 뺀다(실패마다 Error).
Result<void> TerrainLayerOpsRemoveEntries(World& world, const TerrainLayerOpsStack& stack,
                                          StringView operation, Span<const ObjectHandle> components,
                                          const Guid& layer) noexcept {
    ErrorCode first = ErrorCode::None;
    for (const ObjectHandle component : components) {
        auto removed = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                TerrainComponentEditData* data = value.EditData();
                if (data == nullptr) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                auto taken = data->TryRemoveLayer(layer);
                return taken ? Result<void>::Success() : Result<void>::Failure(taken.Error());
            });
        if (!removed) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} edit layer {Operation} could not remove the data of edit "
                       "layer {Layer} from a component: {Error}",
                       stack.terrainGuid, operation, layer, ErrorCodeName(removed.Error()));
            if (first == ErrorCode::None) {
                first = removed.Error();
            }
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

// editLayers 넣기·빼기 쓰기 상태다(EditObjects 콜백이 받는다).
struct TerrainLayerOpsListChange {
    World* world = nullptr;
    usize position = 0;
    // insert면 이 layer를 position에 넣는다.
    ObjectHandle inserted{};
    bool insert = false;
};

EditWrite TerrainLayerOpsListWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainLayerOpsListChange*>(user);
    World& world = *state.world;
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers,
                                                       static_cast<uint32>(state.position),
                                                       PathSelector::Index}};
    const PropertyPath path{Span<const PathStep>(steps)};
    Result<void> written = Result<void>::Success();
    if (state.insert) {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::ObjectReference;
        value.reference = state.inserted;
        written = PathInsertElement(world.Objects(), world.Access(), object, path, &value);
    } else {
        written = PathRemoveElement(world.Objects(), world.Access(), object, path);
    }

    EditWrite result;
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// editLayers를 바꾼다(EditObjects 한 번). 실패는 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsChangeList(World& world, ObjectHandle terrain,
                                       const TerrainLayerOpsStack& stack, StringView operation,
                                       TerrainLayerOpsListChange& change) noexcept {
    const PathStep steps[TerrainLayerOpsPathSteps] = {{TerrainLayerOpsFieldIds().editLayers}};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Committed}};
    const ObjectHandle objects[] = {terrain};
    const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &TerrainLayerOpsListWrite, &change);
    ErrorCode error = ErrorCode::None;
    if (!edited) {
        error = edited.Error();
    } else if (edited.Value().written != 1) {
        error = edited.Value().firstError == ErrorCode::None ? ErrorCode::InvalidArgument
                                                             : edited.Value().firstError;
    }

    if (error == ErrorCode::None) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainTools,
               "Terrain {Terrain} edit layer {Operation} could not change the edit layer list: "
               "{Error}",
               stack.terrainGuid, operation, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

Result<TerrainEditLayerRefusal> CanDeleteTerrainEditLayer(World& world, ObjectHandle terrain,
                                                          const Guid& layer) noexcept {
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    if (stack.layers.Size() <= 1) {
        return Result<TerrainEditLayerRefusal>::Success(TerrainEditLayerRefusal::LastLayer);
    }

    return TerrainLayerOpsLockedRefusal(world, stack);
}

Result<TerrainEditLayerRefusal>
CanCreateTerrainEditLayer(World& world, ObjectHandle terrain, TypeId kind,
                          const TerrainSettings& settings) noexcept {
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<TerrainEditLayerRefusal>::Failure(read.Error());
    }

    if (auto type = TerrainLayerOpsCheckKind(world, stack, kind, false); !type) {
        return Result<TerrainEditLayerRefusal>::Failure(type.Error());
    }

    usize kindCount = 0;
    return TerrainLayerOpsCreateRefusal(world, stack, kind, settings, kindCount);
}

Result<Guid> CreateTerrainEditLayer(World& world, ObjectHandle terrain, TypeId kind, Name name,
                                    const TerrainSettings& settings,
                                    TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("create");
    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return Result<Guid>::Failure(read.Error());
    }

    auto type = TerrainLayerOpsCheckKind(world, stack, kind, true);
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    usize kindCount = 0;
    auto refusal = TerrainLayerOpsCreateRefusal(world, stack, kind, settings, kindCount);
    if (!refusal) {
        return Result<Guid>::Failure(TerrainLayerOpsFailed(
            stack.terrainGuid, operation, "read the edit layer kinds", refusal.Error()));
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuseCreate(stack, TerrainLayerOpsTypeBaseName(type.Value()),
                                           refusal.Value(), kindCount);
    }

    // 편집 원천은 EditObjects를 거치지 않으므로 편집 진입을 직접 본다.
    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return Result<Guid>::Failure(entered.Error());
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return Result<Guid>::Failure(owner.Error());
    }

    auto guid = TryNewGuid();
    if (!guid) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} could not make a new edit layer GUID: {Error}",
                   stack.terrainGuid, ErrorCodeName(guid.Error()));
        return Result<Guid>::Failure(guid.Error());
    }

    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} cannot name a new edit layer: the world object registry "
                   "has no name pool",
                   stack.terrainGuid);
        return Result<Guid>::Failure(ErrorCode::NotReady);
    }

    const Guid layer = guid.Value();
    Array<ObjectHandle> components(TerrainAllocator());
    ObjectHandle created{};
    // 객체를 만든 뒤의 실패다(묶음을 놓은 뒤 객체를 없앤다).
    ErrorCode failure = ErrorCode::None;
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<Guid>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<TerrainEditLayerData> entries(TerrainAllocator());
        if (auto reserved = components.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        if (auto reserved = entries.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry list", reserved.Error()));
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            TerrainComponentEditData& data = edit.EditData(index);
            if (data.FindLayer(layer) != nullptr) {
                const IntVec2 key = edit.ComponentKey(index);
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} component at grid key ({X}, {Y}) already has data "
                           "for the new edit layer {Layer}",
                           stack.terrainGuid, key.x, key.y, layer);
                return Result<Guid>::Failure(ErrorCode::InvalidArgument);
            }

            auto entry = TerrainLayerOpsNeutralEntry(layer, data.VertexCount());
            if (!entry) {
                return Result<Guid>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "prepare the new entry", entry.Error()));
            }

            // 뒤 넣기가 할당하지 않게 자리를 미리 잡는다(용량만 바뀐다).
            if (auto reserved = data.layers.TryReserve(data.layers.Size() + 1); !reserved) {
                return Result<Guid>::Failure(TerrainLayerOpsFailed(
                    stack.terrainGuid, operation, "reserve a component entry", reserved.Error()));
            }

            (void)entries.TryPushBack(Move(entry.Value()));
            (void)components.TryPushBack(edit.ComponentAt(index));
        }

        auto layerName = TerrainLayerOpsUniqueLayerName(world, stack, *names, name);
        if (!layerName) {
            return Result<Guid>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "name the new edit layer", layerName.Error()));
        }

        String objectName(TerrainAllocator());
        if (auto named = TerrainLayerOpsUniqueObjectName(world, terrain, type.Value(), objectName);
            !named) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} could not name the new edit layer object: {Error}",
                       stack.terrainGuid, ErrorCodeName(named.Error()));
            return Result<Guid>::Failure(named.Error());
        }

        auto made = sink.CreateSubobject(world, terrain, kind, objectName.View());
        if (!made) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} could not create the edit layer object {Name}: {Error}",
                       stack.terrainGuid, objectName.View(), ErrorCodeName(made.Error()));
            return Result<Guid>::Failure(made.Error());
        }

        created = made.Value();
        // 첫 값은 편집 밖 직접 쓰기다(아직 어디에도 이어지지 않았다 — UE도 생성 뒤 SetName).
        const Name chosen = layerName.Value();
        auto set = world.With<TerrainEditLayer>(created, [&](TerrainEditLayer& value) noexcept {
            value.guid = layer;
            value.name = chosen;
        });
        if (!set) {
            failure = TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                            "set up the new edit layer object", set.Error());
        }

        for (usize index = 0; failure == ErrorCode::None && index < edit.ComponentCount();
             ++index) {
            TerrainLayerEntryRecord record;
            record.component = edit.ComponentAt(index);
            record.layerGuid = layer;
            record.position = edit.EditData(index).layers.Size();
            record.change = TerrainLayerEntryChange::Added;
            if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                !recorded) {
                failure = recorded.Error();
            }
        }

        for (usize index = 0; failure == ErrorCode::None && index < edit.ComponentCount();
             ++index) {
            TerrainComponentEditData& data = edit.EditData(index);
            auto inserted = data.TryInsertLayer(data.layers.Size(), Move(entries[index]));
            if (inserted) {
                continue;
            }

            failure = TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                            "add the data of the new edit layer", inserted.Error());
            for (usize back = index; back > 0; --back) {
                if (auto removed = edit.EditData(back - 1).TryRemoveLayer(layer); !removed) {
                    (void)TerrainLayerOpsFailed(stack.terrainGuid, operation,
                                                "remove the data it added", removed.Error());
                }
            }
        }
    }

    // 객체는 묶음(component Borrow)을 놓은 뒤 없앤다(에디터 sink의 DestroySubobjectsRecorded는
    // Borrow가 있으면 GC 안전 지점이 아니라 Busy다).
    if (failure != ErrorCode::None) {
        (void)TerrainLayerOpsDestroy(world, sink, stack, operation, created);
        return Result<Guid>::Failure(failure);
    }

    // 묶음을 놓은 뒤 주인 목록을 바꾼다(묶음이 사는 동안 edit layer 목록을 바꾸지 않는다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = stack.layers.Size();
    change.inserted = created;
    change.insert = true;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        // 되돌림 실패는 각각 Error를 남긴다(남은 것은 호출자 Cancel이 되돌린다).
        (void)TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), layer);
        (void)TerrainLayerOpsDestroy(world, sink, stack, operation, created);
        return Result<Guid>::Failure(listed.Error());
    }

    return Result<Guid>::Success(layer);
}

Result<void> DeleteTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                    TerrainChangeSink& sink) noexcept {
    constexpr StringView operation("delete");
    TerrainLayerOpsStack stack;
    if (auto opened = TerrainLayerOpsOpen(world, terrain, layer, stack); !opened) {
        return opened;
    }

    if (stack.layers.Size() <= 1) {
        (void)TerrainLayerOpsRefuse(stack, layer, "The last layer cannot be deleted");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto locked = TerrainLayerOpsLockedRefusal(world, stack);
    if (!locked) {
        return Result<void>::Failure(locked.Error());
    }

    if (locked.Value() != TerrainEditLayerRefusal::None) {
        (void)TerrainLayerOpsRefuse(stack, layer, "Cannot delete a locked edit layer");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = world.Objects().CheckEditEntry(world.Access()); !entered) {
        return entered;
    }

    if (auto owner = TerrainLayerOpsCheckOwnerEdit(world, terrain, stack, operation); !owner) {
        return owner;
    }

    Array<ObjectHandle> components(TerrainAllocator());
    {
        auto opened = TerrainLayerOpsOpenEdit(world, stack, operation, sink);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        Array<usize> positions(TerrainAllocator());
        if (auto reserved = components.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its component list", reserved.Error()));
        }

        if (auto reserved = positions.TryReserve(edit.ComponentCount()); !reserved) {
            return Result<void>::Failure(TerrainLayerOpsFailed(
                stack.terrainGuid, operation, "reserve its entry positions", reserved.Error()));
        }

        usize bytes = 0;
        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            const TerrainComponentEditData& data = edit.EditData(index);
            auto position = data.FindLayerIndex(layer);
            if (!position) {
                // 묶음 열기(TerrainEditData::Create)가 모든 component의 layer 항목을 확인했다.
                const IntVec2 key = edit.ComponentKey(index);
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} component at grid key ({X}, {Y}) has no data for "
                           "edit layer {Layer}",
                           stack.terrainGuid, key.x, key.y, layer);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bytes += TerrainLayerOpsEntryBytes(data.layers[position.Value()]);
            (void)positions.TryPushBack(position.Value());
            (void)components.TryPushBack(edit.ComponentAt(index));
        }

        for (usize index = 0; index < edit.ComponentCount(); ++index) {
            TerrainLayerEntryRecord record;
            record.component = edit.ComponentAt(index);
            record.layerGuid = layer;
            record.position = positions[index];
            record.change = TerrainLayerEntryChange::Removed;
            record.removed = &edit.EditData(index).layers[positions[index]];
            if (auto recorded = TerrainLayerOpsRecordEntry(sink, stack, operation, record);
                !recorded) {
                return recorded;
            }
        }

        // 기록이 모두 끝났다. 예산을 넘었으면 알린다(기록이 실패한 조작에는 남기지 않는다).
        const usize budget = sink.SnapshotBudgetBytes();
        if (bytes > budget) {
            Log::Warning(LogTerrainTools,
                         "Terrain {Terrain} edit layer {Layer} {Operation} records {Bytes} bytes, "
                         "more than the undo budget of {Budget} bytes; it may not be undoable",
                         stack.terrainGuid, layer, operation, bytes, budget);
        }
    }

    // 목록 빼기가 실패하면 아무것도 바뀌지 않았다(항목은 그대로다 — 받은 기록은 되돌려도 같다).
    TerrainLayerOpsListChange change;
    change.world = &world;
    change.position = stack.target;
    if (auto listed = TerrainLayerOpsChangeList(world, terrain, stack, operation, change);
        !listed) {
        return listed;
    }

    // 항목 빼기는 할당이 없어 실패하지 않는다(실패는 불변식 위반 — Error, 호출자가 Cancel한다).
    if (auto removed =
            TerrainLayerOpsRemoveEntries(world, stack, operation, components.View(), layer);
        !removed) {
        return removed;
    }

    if (auto destroyed =
            TerrainLayerOpsDestroy(world, sink, stack, operation, stack.layers[stack.target]);
        !destroyed) {
        return destroyed;
    }

    return TerrainLayerOpsRequestMerge(world, stack, operation,
                                       TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
