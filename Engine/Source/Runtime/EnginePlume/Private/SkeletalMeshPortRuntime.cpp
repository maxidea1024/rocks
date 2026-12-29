#include "SkeletalMeshPortRuntime.h"

#include "EnginePlumeLog.h"
#include "PlumePortCompiledCalls.h"
#include "PlumePortWorld.h"
#include "PlumeSkinningDataCache.h"
#include "PlumeUvMappingCache.h"
#include "SkeletalMeshPortFunctions.h"
#include "SkeletalMeshPortInstanceData.h"
#include "SkeletalMeshPortMeshData.h"
#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortResolve.h"
#include "SkeletalMeshPortTransforms.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/PlacementNew.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <Task/TaskLane.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

// SkeletalMeshPort 실행 객체의 초기화·tick이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.4·9.21.5절 — UE UNiagaraDataInterfaceSkeletalMesh
// InitPerInstanceData 2234·PerInstanceTick 2417·ResetRequired 2280).
namespace rocks {

namespace {

SkeletalMeshPortInstanceData& SkeletalStateOf(void* data) noexcept {
    return *static_cast<SkeletalMeshPortInstanceData*>(data);
}

bool SameFound(const SkeletalMeshPortInstanceData& state,
               const SkeletalMeshPortFound& found) noexcept {
    return state.sourceComponent == found.component && state.meshAsset == found.meshAsset &&
           state.meshPath.View() == found.meshPath.View() && state.userObject == found.userObject;
}

// 컴포넌트의 지금 로드 사본 generation이다(사본이 없거나 컴포넌트가 아니면 0).
uint64 CopyGeneration(World* world, ObjectHandle component) noexcept {
    if (world == nullptr || component.IsNull()) {
        return 0;
    }

    auto generation =
        world->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
            const SharedPtr<const SkinnedMeshShared>& copy = mesh.LoadedSkinnedMeshShared();
            return copy ? copy->generation : uint64{0};
        });
    return generation ? generation.Value() : 0;
}

// 컴포넌트가 메시 참조를 가지는가다(로드 대기와 메시 없음을 가른다).
bool HasSkinnedMeshReference(World* world, ObjectHandle component) noexcept {
    if (world == nullptr) {
        return false;
    }

    auto has =
        world->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
            return !mesh.GetSkinnedAsset().IsNull();
        });
    return has && has.Value();
}

// 찾기 1의 그 밖 객체 Warning이다(9.21.4절 — 인스턴스 데이터마다 한 번).
void WarnUserType(SkeletalMeshPortInstanceData& state, const SkeletalMeshPortSettings& settings,
                  const PlumePortWorld& world) noexcept {
    if (state.warnedUserType) {
        return;
    }

    state.warnedUserType = true;
    Result<TypeLease> type = Result<TypeLease>::Failure(ErrorCode::NotFound);
    if (world.world != nullptr &&
        state.userObject.registry == world.world->Objects().HandleDomain()) {
        type = world.world->Objects().AcquireType(world.world->Access(), state.userObject);
    } else if (world.manager != nullptr) {
        ObjectRegistry& registry = world.manager->Registry();
        if (state.userObject.registry == registry.HandleDomain()) {
            type = registry.AcquireType(registry.OwnerAccess(), state.userObject);
        }
    }

    Log::Warning(LogEnginePlume,
                 "Plume port SkeletalMeshPort of system {System} user parameter {Parameter} holds "
                 "{Type}, which is neither an actor nor a skeletal mesh component",
                 state.instance->SystemName(), settings.meshParameter.View(),
                 type ? type.Value().Name() : StringView("an unknown object"));
}

// 초기화 9(Docs/Design/Plume/09-DataPorts/09.21.8-Pu8g4UvMapping.ko.md — UE Init 1968–1995): UV
// 찾기 함수를 부르고 메시가 있으면 World 캐시에서 UV 셋 uvSet 매핑을 연다. 정점 창이 없으면 메시
// 검사가 이미 알렸으므로 조용히 매핑 없음이다. UV 셋이 음수이거나 채널 수 이상이면(UE는 음수를
// 통과시켜 범위 밖을 읽는다 — PUD350) 또는 만들기가 실패하면 Warning 뒤 매핑 없음이다(초기화마다
// 한 번 — UV 셋이 바뀌면 인스턴스를 다시 만든다).
void OpenSkinnedUvMapping(SkeletalMeshPortInstanceData& state,
                          const PlumePortInstanceContext& context, int32 uvSet) noexcept {
    namespace names = skeletal_mesh_port;
    state.uvMappingUsed =
        state.meshValid &&
        PlumePortCallsAny(context.compiled, context.source, [](StringView function) noexcept {
            return function == names::GetTriangleCoordAtUV ||
                   function == names::GetTriangleCoordInAabb;
        });
    if (!state.uvMappingUsed || !state.lod.HasValue() || state.manager == nullptr) {
        return;
    }

    const uint32 channels = state.lod->TexCoordChannels();
    if (uvSet < 0 || static_cast<uint32>(uvSet) >= channels) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} cannot build a UV mapping for "
                     "UV set {UvSet} - mesh {Mesh} has {Count} UV channels",
                     context.instance->SystemName(), uvSet, state.meshAsset, channels);
        return;
    }

    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    // manager가 있으면 subsystem이 있고(PlumePortWorldOf) 캐시는 subsystem 초기화가 만든다.
    ROCKS_ASSERT(plume != nullptr && plume->UvMappings() != nullptr);
    PlumeUvMappingCache* cache = plume->UvMappings();

    auto mapping = cache->Acquire(*state.manager, state.lease, state.meshObject, state.lodIndex,
                                  static_cast<uint32>(uvSet), *state.lod);
    if (!mapping) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not build the UV "
                     "mapping of mesh {Mesh} ({Error})",
                     context.instance->SystemName(), state.meshAsset,
                     ErrorCodeName(mapping.Error()));
        return;
    }

    state.uvMapping = Move(mapping.Value());
}

} // namespace

SkeletalMeshPortRuntime::SkeletalMeshPortRuntime(Allocator& allocator,
                                                 SkeletalMeshPortSettings settings) noexcept
    : allocator_(&allocator), settings_(Move(settings)) {
}

void SkeletalMeshPortRuntime::RequestLoad(SkeletalMeshPortInstanceData& state) const noexcept {
    auto warn = [&state](ErrorCode error) noexcept {
        state.warnedLoadFailed = true;
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not load mesh {Mesh} "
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

Result<void> SkeletalMeshPortRuntime::AcquireSkinning(SkeletalMeshPortInstanceData& state,
                                                      const PlumePortInstanceContext& context,
                                                      World& world) const noexcept {
    state.skinningMode = PlumeSkeletalMeshSkinningMode::None;
    if (!state.componentValid || settings_.skinningMode == PlumeSkeletalMeshSkinningMode::None) {
        return Result<void>::Success();
    }

    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    // World가 있으면 subsystem이 있고(PlumePortWorldOf) 캐시는 subsystem 초기화가 만든다.
    ROCKS_ASSERT(plume != nullptr && plume->SkinningData() != nullptr);
    PlumeSkinningDataCache* cache = plume->SkinningData();

    SharedPtr<const SkinnedMeshShared> copy;
    (void)world.With<SkinnedMeshComponent>(
        state.sourceComponent,
        [&copy](SkinnedMeshComponent& mesh) noexcept { copy = mesh.LoadedSkinnedMeshShared(); });
    if (!copy || copy->sourceMesh != state.meshObject) {
        return Result<void>::Success();
    }

    auto data = cache->Acquire(state.sourceComponent, copy);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    PlumeSkinningRequest request;
    if (state.lod.HasValue()) {
        request.lod = state.lodIndex;
        request.preSkin = settings_.skinningMode == PlumeSkeletalMeshSkinningMode::PreSkin;
        request.manager = state.manager;
        request.lease = &state.lease;
        request.vertices = &*state.lod;
    }

    PlumeSkinningUsage usage;
    auto registered = cache->Register(world, *data.Value(), request, usage);
    if (!registered) {
        Log::Error(LogEnginePlume,
                   "Plume port SkeletalMeshPort of system {System} could not allocate skinning "
                   "data for mesh {Mesh}",
                   context.instance->SystemName(), state.meshAsset);
        return Result<void>::Failure(registered.Error());
    }

    if (!registered.Value()) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not read the pose of "
                     "component #{Component}; using the reference pose",
                     context.instance->SystemName(), state.sourceComponent.slot);
        return Result<void>::Success();
    }

    state.skinning = Move(data.Value());
    state.skinningMode = settings_.skinningMode;
    state.registeredLod = usage.lod;
    state.registeredMatrix = usage.matrix;
    state.registeredPreSkin = usage.preSkin;
    return Result<void>::Success();
}

void SkeletalMeshPortRuntime::ReleaseSkinning(SkeletalMeshPortInstanceData& state) noexcept {
    if (state.skinning) {
        PlumeSkinningUsage usage;
        usage.lod = state.registeredLod;
        usage.matrix = state.registeredMatrix;
        usage.preSkin = state.registeredPreSkin;
        PlumeSkinningDataCache::Unregister(*state.skinning, usage);
        state.skinning = SharedPtr<PlumeSkinningData>{};
    }

    state.registeredLod = -1;
    state.registeredMatrix = false;
    state.registeredPreSkin = false;
    state.skinningMode = PlumeSkeletalMeshSkinningMode::None;
}

Result<void>
SkeletalMeshPortRuntime::InitInstance(void* data,
                                      const PlumePortInstanceContext& context) const noexcept {
    SkeletalMeshPortInstanceData* state =
        ConstructAt<SkeletalMeshPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    const PlumePortWorld world = PlumePortWorldOf(*context.instance);
    state->manager = world.manager;
    SkeletalMeshPortFound found(*allocator_);
    const SkeletalMeshPortResolveInput input{&settings_, world.world, world.effectComponent,
                                             &context.instance->Users()};
    if (auto resolved = ResolveSkeletalMeshPortSource(input, found); !resolved) {
        DestroyAt(state);
        return resolved;
    }

    state->sourceComponent = found.component;
    state->componentValid = !found.component.IsNull();
    state->meshAsset = found.meshAsset;
    state->userObject = found.userObject;
    state->resolvedCopyGeneration = CopyGeneration(world.world, found.component);
    if (auto copied = state->meshPath.TryAssign(found.meshPath.View()); !copied) {
        DestroyAt(state);
        return copied;
    }

    if (found.userTypeMismatch) {
        WarnUserType(*state, settings_, world);
    }

    // 초기화 2: 변환(이전 = 지금, dt 0).
    SkeletalMeshPortReadTransforms(*state, world.world);
    SkeletalMeshPortApplyTransforms(*state);
    SkeletalMeshPortKeepPrevious(*state);
    state->transformFrame = world.plume != nullptr ? world.plume->FrameIndex() : 0;
    if (state->meshAsset.IsNull()) {
        if (state->componentValid && HasSkinnedMeshReference(world.world, state->sourceComponent)) {
            // 9.21.5절 "사본이 아직 없음": 로드가 끝나면 tick의 다시 찾기가 다시 만든다.
            state->waitingForCopy = true;
            Log::Info(LogEnginePlume,
                      "Plume port SkeletalMeshPort of system {System} is waiting for component "
                      "#{Component} to load its mesh",
                      context.instance->SystemName(), state->sourceComponent.slot);
        } else {
            // 메시 검사 1: UE는 로그를 내지 않는다(Rocks가 더함 — 결과는 같다).
            Log::Info(LogEnginePlume, "SkeletalMesh port has no valid mesh - {System}",
                      context.instance->SystemName());
        }

        return Result<void>::Success();
    }

    if (world.manager == nullptr) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} has no world asset manager - "
                     "the mesh is not read",
                     context.instance->SystemName());
        return Result<void>::Success();
    }

    Result<void> opened = OpenMesh(*state, context, world.world);
    if (opened && state->meshValid && world.world != nullptr) {
        opened = AcquireSkinning(*state, context, *world.world);
    }

    if (!opened) {
        ReleaseSkinning(*state);
        DestroyAt(state);
        return opened;
    }

    OpenSkinnedUvMapping(*state, context, settings_.uvSetIndex);
    return Result<void>::Success();
}

void SkeletalMeshPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    SkeletalMeshPortInstanceData* state = static_cast<SkeletalMeshPortInstanceData*>(data);
    ReleaseSkinning(*state);
    DestroyAt(state);
}

bool SkeletalMeshPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                           float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    SkeletalMeshPortInstanceData& state = SkeletalStateOf(data);
    const PlumePortWorld world = PlumePortWorldOf(*context.instance);
    // 1. 다시 만들기 판단. 로드 대기: 상주하면 다시 만들고, 실패면 경고 한 번 뒤 대기를 끝낸다.
    if (state.pendingState && state.pendingState->finished) {
        if (state.pendingState->error == ErrorCode::None) {
            return true;
        }

        if (!state.warnedLoadFailed) {
            state.warnedLoadFailed = true;
            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort of system {System} could not load mesh "
                         "{Mesh} ({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(state.pendingState->error));
        }

        state.pendingLoad = LoadTicket{};
        state.pendingState = SharedPtr<StaticMeshPortLoadState>{};
    }

    if (state.componentValid && !PlumePortAlive(world.world, state.sourceComponent)) {
        return true;
    }

    if (!state.meshObject.IsNull()) {
        if (!state.lease.IsValid() || world.manager == nullptr ||
            SkeletalMeshPortMeshObject(*world.manager, state) != state.meshObject) {
            return true;
        }
    }

    SkeletalMeshPortFound found(*allocator_);
    const SkeletalMeshPortResolveInput input{&settings_, world.world, world.effectComponent,
                                             &context.instance->Users()};
    if (auto resolved = ResolveSkeletalMeshPortSource(input, found);
        !resolved || !SameFound(state, found)) {
        return true;
    }

    if (state.componentValid &&
        CopyGeneration(world.world, state.sourceComponent) != state.resolvedCopyGeneration) {
        return true;
    }

    if (state.meshValid && world.manager != nullptr) {
        auto lod = SkeletalMeshPortCurrentLod(*world.manager, state, settings_);
        if (!lod || lod.Value() != state.lodIndex) {
            return true;
        }
    }

    // 2. 변환: 이 World 프레임의 첫 앞 tick이면 이전 = 지금, dt = World 프레임 dt.
    const uint64 frame = world.plume != nullptr ? world.plume->FrameIndex() : 0;
    if (frame != state.transformFrame) {
        SkeletalMeshPortKeepPrevious(state);
        state.frameDeltaSeconds = world.plume->FrameDeltaSeconds();
        state.transformFrame = frame;
    }

    SkeletalMeshPortReadTransforms(state, world.world);
    SkeletalMeshPortApplyTransforms(state);
    // 3. phase tick 안이면 공유 skinning 항목 tick을 부탁한다(solo 효과 길).
    if (state.skinning && world.world != nullptr && state.skinning->tickedFrame != frame) {
        const int32 active = world.plume->ActivePhase();
        if (active >= 0 &&
            PlumeSkinningDataCache::EntryPhase(*world.world, state.sourceComponent) <=
                static_cast<uint32>(active)) {
            PlumeSkinningDataCache::TickEntry(*world.world, *state.skinning, frame);
        }
    }

    return false;
}

PlumePortTickGroups SkeletalMeshPortRuntime::TickGroups(const void* data) const noexcept {
    PlumePortTickGroups groups;
    const auto& state = *static_cast<const SkeletalMeshPortInstanceData*>(data);
    if (!state.componentValid || !settings_.requireCurrentFrameData) {
        return groups;
    }

    const PlumePortWorld world = PlumePortWorldOf(*state.instance);
    if (world.world != nullptr) {
        groups.first = PlumeSkinningDataCache::EntryPhase(*world.world, state.sourceComponent);
    }

    return groups;
}

Result<PlumeVmBoundExternal> SkeletalMeshPortRuntime::Bind(const PlumePortBindInfo& info,
                                                           void* data) const noexcept {
    return BindSkeletalMeshPortFunction(info, data);
}

} // namespace rocks
