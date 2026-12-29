#include "StaticMeshPortRuntime.h"

#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "PlumeUvMappingCache.h"
#include "StaticMeshPortCpuAccess.h"
#include "StaticMeshPortFunctions.h"
#include "StaticMeshPortInstanceData.h"
#include "StaticMeshPortMeshData.h"
#include "StaticMeshPortResolve.h"
#include "StaticMeshPortTransforms.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <Task/TaskLane.h>
#include <World/World.h>

// StaticMeshPort 실행 객체의 초기화·tick이다(Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.4·9.20.5절 — UE UNiagaraDataInterfaceStaticMesh
// InitPerInstanceData·PerInstanceTick).
namespace rocks {

namespace {

StaticMeshPortInstanceData& InstanceStateOf(void* data) noexcept {
    return *static_cast<StaticMeshPortInstanceData*>(data);
}

// 인스턴스의 World·효과 컴포넌트·에셋 매니저다(없으면 null·빈 handle).
struct StaticMeshPortWorld {
    World* world = nullptr;
    ObjectHandle effectComponent;
    AssetManager* manager = nullptr;
};

StaticMeshPortWorld WorldOf(const PlumeSystemInstance& instance) noexcept {
    StaticMeshPortWorld out;
    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(instance);
    if (plume == nullptr) {
        return out;
    }

    out.world = plume->GetWorld();
    out.effectComponent = plume->OwnerComponent(instance);
    const ComponentAssetLoader* loader =
        out.world != nullptr ? out.world->GetSubsystem<ComponentAssetLoader>() : nullptr;
    out.manager = loader != nullptr ? loader->Manager() : nullptr;
    return out;
}

bool SameSource(const StaticMeshPortInstanceData& state,
                const StaticMeshPortFound& found) noexcept {
    return state.sourceComponent == found.component && state.meshAsset == found.meshAsset &&
           state.meshPath.View() == found.meshPath.View() && state.meshObject == found.meshObject;
}

bool HasMesh(const StaticMeshPortFound& found) noexcept {
    return !found.meshAsset.IsNull();
}

// handle이 이 World에서 살아 있는가다(지운 컴포넌트는 거짓).
bool Alive(World* world, ObjectHandle handle) noexcept {
    if (world == nullptr || handle.IsNull()) {
        return false;
    }

    return static_cast<bool>(world->Objects().AcquireType(world->Access(), handle));
}

// tick 5: BuildUvMapping이 UV 셋을 정했고 매핑이 없으면 World 캐시에서 연다(Docs/Design/Plume/
// 09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "World 캐시" — UE UpdateUvMapping). UV 찾기 함수가
// 없거나 메시가 없으면 매핑 없음이다. UV 셋이 채널 수 이상이거나 만들기가 실패하면 인스턴스마다
// Warning 한 번 뒤 매핑 없음이다.
void OpenUvMapping(StaticMeshPortInstanceData& state, const PlumePortInstanceContext& context,
                   AssetManager* manager) noexcept {
    if (!state.uvMappingUsed || !state.meshValid || !state.lod.HasValue() || manager == nullptr) {
        return;
    }

    // 음수(−1 밖 — −1은 요청 없음이라 여기 오지 않는다)와 채널 수 이상은 쓸 수 없는 UV 셋이다(UE는
    // 음수를 채널 검사가 통과시켜 범위 밖을 읽는다 — PUD350).
    const uint32 channels = state.lod->TexCoordChannels();
    if (state.uvMappingSet < 0 || static_cast<uint32>(state.uvMappingSet) >= channels) {
        if (!state.warnedUvMappingSet) {
            state.warnedUvMappingSet = true;
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System} cannot build a UV mapping "
                         "for UV set {UvSet} - mesh {Mesh} has {Count} UV channels",
                         context.instance->SystemName(), state.uvMappingSet, state.meshAsset,
                         channels);
        }

        return;
    }

    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    PlumeUvMappingCache* cache = plume != nullptr ? plume->UvMappings() : nullptr;
    if (cache == nullptr) {
        // World 밖 인스턴스다(초기화가 이미 경고함 — PUD357).
        return;
    }

    auto mapping =
        cache->Acquire(*manager, state.lease, StaticMeshPortMeshObject(*manager, state),
                       state.lodIndex, static_cast<uint32>(state.uvMappingSet), *state.lod);
    if (!mapping) {
        if (!state.warnedUvMappingBuild) {
            state.warnedUvMappingBuild = true;
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System} could not build the UV "
                         "mapping of mesh {Mesh} ({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(mapping.Error()));
        }

        return;
    }

    state.uvMapping = Move(mapping.Value());
}

} // namespace

StaticMeshPortRuntime::StaticMeshPortRuntime(Allocator& allocator,
                                             StaticMeshPortSettings settings) noexcept
    : allocator_(&allocator), settings_(Move(settings)) {
}

int32 StaticMeshPortRuntime::RequestedLod(const StaticMeshPortInstanceData& state) const noexcept {
    if (settings_.lodIndexUser.IsEmpty()) {
        return settings_.lodIndex;
    }

    // UE LODIndexUserBinding: 묶였는데 값을 찾지 못하면 lodIndex다.
    const PlumeParameterStore& users = state.instance->Users();
    auto index = users.FindIndex(settings_.lodIndexUser.View());
    if (!index || users.TypeAt(index.Value()) != PlumeTypes::Int) {
        return settings_.lodIndex;
    }

    const Span<const uint8> bytes = users.ValueAt(index.Value());
    if (bytes.Size() != sizeof(int32)) {
        return settings_.lodIndex;
    }

    int32 value = 0;
    platform::MemoryCopy(&value, bytes.Data(), sizeof(int32));
    return value;
}

void StaticMeshPortRuntime::RequestLoad(StaticMeshPortInstanceData& state) const noexcept {
    auto warn = [&state](ErrorCode error) noexcept {
        state.warnedLoadFailed = true;
        Log::Warning(LogEnginePlume,
                     "Plume port StaticMeshPort of system {System} could not load mesh {Mesh} "
                     "({Error})",
                     state.instance->SystemName(), state.meshAsset, ErrorCodeName(error));
    };

    AssetRequest request;
    request.id = state.meshAsset;
    auto ticket = state.manager->RequestAsset(request);
    if (!ticket) {
        warn(ticket.Error());
        return;
    }

    auto load = SharedPtr<StaticMeshPortLoadState>::TryMake(*allocator_);
    if (!load) {
        warn(load.Error());
        return;
    }

    auto callback = AssetReadyCallback::TryCreate(
        *allocator_, [result = load.Value()](Result<AssetLease> lease,
                                             const AssetDiagnostic& diagnostic) noexcept {
            (void)diagnostic;
            result->finished = true;
            if (lease) {
                result->lease = Move(lease.Value());
            } else {
                result->error = lease.Error();
            }
        });
    if (!callback) {
        warn(callback.Error());
        return;
    }

    if (auto waiting =
            state.manager->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !waiting) {
        warn(waiting.Error());
        return;
    }

    state.pendingLoad = Move(ticket.Value());
    state.pendingState = Move(load.Value());
}

Result<void>
StaticMeshPortRuntime::InitInstance(void* data,
                                    const PlumePortInstanceContext& context) const noexcept {
    if (engine_plume_variables::StaticMeshFailPortVar.GetOrDefault()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StaticMeshPortInstanceData* state = ConstructAt<StaticMeshPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    state->instanceIndex = settings_.instanceIndex;
    const StaticMeshPortWorld world = WorldOf(*context.instance);
    state->manager = world.manager;
    StaticMeshPortFound found(*allocator_);
    const StaticMeshPortResolveInput input{&settings_, world.world, world.effectComponent,
                                           &context.instance->Users(), world.manager};
    if (auto resolved = ResolveStaticMeshPortSource(input, found); !resolved) {
        DestroyAt(state);
        return resolved;
    }

    state->sourceComponent = found.component;
    state->componentValid = !found.component.IsNull();
    state->meshAsset = found.meshAsset;
    state->meshObject = found.meshObject;
    if (auto copied = state->meshPath.TryAssign(found.meshPath.View()); !copied) {
        DestroyAt(state);
        return copied;
    }

    StaticMeshPortReadTransforms(*state, world.world);
    StaticMeshPortApplyTransforms(*state);
    StaticMeshPortKeepPrevious(*state);
    if (settings_.usePhysicsBodyVelocity) {
        StaticMeshPortReadPhysicsVelocity(*state, world.world);
    }

    if (!HasMesh(found)) {
        // UE Init 880: 메시가 없으면 Log 수준 한 줄이다.
        Log::Info(LogEnginePlume, "StaticMesh port has no valid mesh - {System}",
                  context.instance->SystemName());
        return Result<void>::Success();
    }

    if (world.manager == nullptr) {
        Log::Warning(LogEnginePlume,
                     "Plume port StaticMeshPort of system {System} has no world asset manager - "
                     "the mesh is not read",
                     context.instance->SystemName());
        return Result<void>::Success();
    }

    if (auto opened = OpenMesh(*state, context); !opened) {
        DestroyAt(state);
        return opened;
    }

    // 초기화 8: UV 찾기 함수가 결합됐고 메시가 있으면 UV 매핑을 쓴다(UE UvMappingUsage).
    state->uvMappingUsed =
        state->meshValid && StaticMeshPortCallsUvLookup(context.compiled, context.source);
    return Result<void>::Success();
}

void StaticMeshPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<StaticMeshPortInstanceData*>(data));
}

bool StaticMeshPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                         float deltaSeconds) const noexcept {
    StaticMeshPortInstanceData& state = InstanceStateOf(data);
    const StaticMeshPortWorld world = WorldOf(*context.instance);
    // 로드 대기: 상주하면 다시 만들고, 실패면 경고 한 번 뒤 대기를 끝낸다(메시 없음으로 남는다).
    if (state.pendingState && state.pendingState->finished) {
        if (state.pendingState->error == ErrorCode::None) {
            return true;
        }

        if (!state.warnedLoadFailed) {
            state.warnedLoadFailed = true;
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System} could not load mesh {Mesh} "
                         "({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(state.pendingState->error));
        }

        state.pendingLoad = LoadTicket{};
        state.pendingState = SharedPtr<StaticMeshPortLoadState>{};
    }

    if (state.componentValid && !Alive(world.world, state.sourceComponent)) {
        return true;
    }

    if (state.meshValid) {
        if (!state.lease.IsValid() || world.manager == nullptr ||
            StaticMeshPortMeshObject(*world.manager, state).IsNull()) {
            return true;
        }
    }

    StaticMeshPortFound found(*allocator_);
    const StaticMeshPortResolveInput input{&settings_, world.world, world.effectComponent,
                                           &context.instance->Users(), world.manager};
    if (auto resolved = ResolveStaticMeshPortSource(input, found);
        !resolved || !SameSource(state, found)) {
        return true;
    }

    if (state.meshValid) {
        int32 lod = -1;
        const int32 requested = RequestedLod(state);
        const ObjectHandle mesh = StaticMeshPortMeshObject(*world.manager, state);
        auto read = world.manager->With(state.lease, [&](ObjectHandle representative) noexcept {
            (void)representative;
            ObjectRegistry& registry = world.manager->Registry();
            auto borrowed = registry.Resolve<StaticMesh>(registry.OwnerAccess(), mesh);
            if (!borrowed) {
                return;
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return;
            }

            int32 minLod = 0;
            lod = StaticMeshPortSelectLod(*value.Value(), requested,
                                          settings_.allowSamplingFromStreamingLods, minLod);
        });
        if (!read || lod < 0 || lod != state.lodIndex) {
            return true;
        }
    }

    state.deltaSeconds = deltaSeconds;
    if (settings_.captureTransformsPerFrame) {
        StaticMeshPortKeepPrevious(state);
        StaticMeshPortReadTransforms(state, world.world);
        StaticMeshPortApplyTransforms(state);
    }

    if (settings_.usePhysicsBodyVelocity) {
        StaticMeshPortReadPhysicsVelocity(state, world.world);
    }

    if (state.uvMappingSet != StaticMeshPortNoUvSet && !state.uvMapping) {
        OpenUvMapping(state, context, world.manager);
    }

    return false;
}

Result<PlumeVmBoundExternal> StaticMeshPortRuntime::Bind(const PlumePortBindInfo& info,
                                                         void* data) const noexcept {
    return BindStaticMeshPortFunction(info, data);
}

} // namespace rocks
