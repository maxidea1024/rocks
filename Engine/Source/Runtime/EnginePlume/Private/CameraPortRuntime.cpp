#include <EnginePlume/CameraPortRuntime.h>

#include "CameraPortInstanceData.h"
#include "CameraPortNames.h"
#include "EnginePlumeLog.h"

#include <Base/Compiler.h>
#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <World/Camera/CameraComponent.h>
#include <World/World.h>

// CameraPort 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md —
// UE UNiagaraDataInterfaceCamera PerInstanceTick·GetVMExternalFunction).
namespace rocks {

namespace {

namespace camera_names = camera_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 CameraPortVmTrue = -1;
constexpr int32 CameraPortVmFalse = 0;
constexpr uint32 CameraPortAxes = 3;
// UE UE_PI(float)와 GlobalVectorConstants::DEG_TO_RAD(UE_PI / 180.f — float 나누기)다. UE
// FRotationMatrix(double)는 이 float 값을 넓혀 곱한다(Cloth 11.2.4절 ClothCollisionAxis와 같은
// 확인).
constexpr float CameraPortPiFloat = 3.1415926535897932f;
constexpr double CameraPortDegreesToRadians = static_cast<double>(CameraPortPiFloat / 180.0f);

// GetCameraPropertiesCPU/GPU 출력 차례다: 위치 xyz, Forward xyz, Up xyz, Right xyz, Viewport Size
// xy, Near Clip Plane.
constexpr uint32 PositionOutput = 0;
constexpr uint32 ForwardOutput = 3;
constexpr uint32 UpOutput = 6;
constexpr uint32 RightOutput = 9;
constexpr uint32 ViewportOutput = 12;
constexpr uint32 NearClipOutput = 14;
// 입력 차례다: Particle ID(index, acquireTag), 그다음 Max Valid Results 또는 Particle Position
// World xyz.
constexpr uint32 ParticleIndexInput = 0;
constexpr uint32 ParticleTagInput = 1;
constexpr uint32 SecondInput = 2;

CameraPortInstanceData& StateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<CameraPortInstanceData*>(context.UserData());
}

PlumeParticleId InputParticle(const PlumeVmExternalContext& context, int32 row) noexcept {
    PlumeParticleId particle;
    particle.index = context.InputInt(ParticleIndexInput, row);
    particle.acquireTag = context.InputInt(ParticleTagInput, row);
    return particle;
}

bool ParticleLess(const PlumeParticleId& a, const PlumeParticleId& b) noexcept {
    return a.index != b.index ? a.index < b.index : a.acquireTag < b.acquireTag;
}

bool SameParticle(const PlumeParticleId& a, const PlumeParticleId& b) noexcept {
    return a.index == b.index && a.acquireTag == b.acquireTag;
}

// 가까운 차례다(UE StableSort의 A.DistanceSquared < B.DistanceSquared — 같은 거리는 넣은 차례).
// NaN 거리(유한하지 않은 입자 위치)는 UE에서 차례가 정해지지 않는다. Rocks는 엄격 약순서를 지키려고
// 모든 수 뒤에 넣은 차례로 둔다.
bool CloserFirst(const CameraPortDistance& a, const CameraPortDistance& b) noexcept {
    const bool aNan = math::IsNaN(a.distanceSquared);
    const bool bNan = math::IsNaN(b.distanceSquared);
    if (aNan != bNan) {
        return bNan;
    }

    if (!aNan && a.distanceSquared != b.distanceSquared) {
        return a.distanceSquared < b.distanceSquared;
    }

    return a.order < b.order;
}

// ID 차례, 같은 ID는 가까운 순위 먼저다.
bool RankLess(const CameraPortRank& a, const CameraPortRank& b) noexcept {
    if (!SameParticle(a.particle, b.particle)) {
        return ParticleLess(a.particle, b.particle);
    }

    return a.rank < b.rank;
}

void WarnAppendFailure(CameraPortInstanceData& state) noexcept {
    if (state.warnedAppendFailure) {
        return;
    }

    state.warnedAppendFailure = true;
    Log::Warning(LogEnginePlume,
                 "Plume port CameraPort of system {System} dropped particle distances: out of "
                 "memory",
                 state.instance->SystemName());
}

// sortedDistances에서 순위 표를 만든다(9.18.5절). 할당 실패면 두 배열을 비운다(이번 프레임 질의는
// 모두 거짓).
void BuildRanks(CameraPortInstanceData& state) noexcept {
    state.ranks.Clear();
    const usize count = state.sortedDistances.Size();
    if (count == 0) {
        return;
    }

    if (auto reserved = state.ranks.TryReserve(count); !reserved) {
        state.sortedDistances.Clear();
        WarnAppendFailure(state);
        return;
    }

    for (usize index = 0; index < count; ++index) {
        // 용량을 잡았으므로 실패하지 않는다.
        (void)state.ranks.TryPushBack(
            CameraPortRank{state.sortedDistances[index].particle, static_cast<uint32>(index)});
    }

    algo::Sort(state.ranks.View(), &RankLess);
    // 같은 ID는 첫째(가장 가까운 순위)만 남긴다.
    usize kept = 0;
    for (usize index = 0; index < count; ++index) {
        if (kept != 0 &&
            SameParticle(state.ranks[kept - 1].particle, state.ranks[index].particle)) {
            continue;
        }

        state.ranks[kept] = state.ranks[index];
        ++kept;
    }

    (void)state.ranks.TryResize(kept);
}

// UE FRotationMatrix(rotation)의 X·Y·Z축(GetScaledAxis — 행 0·1·2)이다(RotationTranslationMatrix.h
// 44–85). sin·cos는 double이다(UE double VectorSinCos — SVML _mm_sincos_pd).
struct CameraPortAxesValue {
    Vec3d forward;
    Vec3d right;
    Vec3d up;
};

CameraPortAxesValue RotationAxes(const Rotator<double>& rotation) noexcept {
    double sp = 0.0;
    double cp = 0.0;
    double sy = 0.0;
    double cy = 0.0;
    double sr = 0.0;
    double cr = 0.0;
    math::SinCos(rotation.pitch * CameraPortDegreesToRadians, sp, cp);
    math::SinCos(rotation.yaw * CameraPortDegreesToRadians, sy, cy);
    math::SinCos(rotation.roll * CameraPortDegreesToRadians, sr, cr);
    CameraPortAxesValue axes;
    axes.forward = Vec3d(cp * cy, cp * sy, sp);
    axes.right = Vec3d(sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp);
    axes.up = Vec3d(-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp);
    return axes;
}

void SetFloat3(const PlumeVmExternalContext& context, uint32 output, int32 row,
               const float (&value)[CameraPortAxes]) noexcept {
    for (uint32 axis = 0; axis < CameraPortAxes; ++axis) {
        context.SetOutputFloat(output + axis, row, value[axis]);
    }
}

ErrorCode GetFieldOfViewRows(const PlumeVmExternalContext& context) noexcept {
    const float fov = StateOf(context).cameraFov;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, fov);
    }

    return ErrorCode::None;
}

ErrorCode GetCameraPropertiesRows(const PlumeVmExternalContext& context) noexcept {
    const CameraPortInstanceData& state = StateOf(context);
    const CameraPortAxesValue axes = RotationAxes(state.cameraRotation);
    // UE FVector3f(FVector): double 성분을 float로 반올림한다.
    const float position[CameraPortAxes] = {state.cameraLocation.x, state.cameraLocation.y,
                                            state.cameraLocation.z};
    const float forward[CameraPortAxes] = {static_cast<float>(axes.forward.x),
                                           static_cast<float>(axes.forward.y),
                                           static_cast<float>(axes.forward.z)};
    const float up[CameraPortAxes] = {static_cast<float>(axes.up.x), static_cast<float>(axes.up.y),
                                      static_cast<float>(axes.up.z)};
    const float right[CameraPortAxes] = {static_cast<float>(axes.right.x),
                                         static_cast<float>(axes.right.y),
                                         static_cast<float>(axes.right.z)};
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetFloat3(context, PositionOutput, row, position);
        SetFloat3(context, ForwardOutput, row, forward);
        SetFloat3(context, UpOutput, row, up);
        SetFloat3(context, RightOutput, row, right);
        context.SetOutputFloat(ViewportOutput, row, state.viewportSize.x);
        context.SetOutputFloat(ViewportOutput + 1, row, state.viewportSize.y);
        context.SetOutputFloat(NearClipOutput, row, state.nearClipPlane);
    }

    return ErrorCode::None;
}

ErrorCode GetSplitscreenInfoRows(const PlumeVmExternalContext& context) noexcept {
    const int32 mode = static_cast<int32>(StateOf(context).splitScreen);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, mode);
    }

    return ErrorCode::None;
}

// UE GetClosestParticles: n은 첫 행의 값 하나다. 지난 프레임 앞 min(n, 정렬 수)개에 드는지를 낸다.
ErrorCode QueryClosestParticlesRows(const PlumeVmExternalContext& context) noexcept {
    const CameraPortInstanceData& state = StateOf(context);
    if (context.RowCount() <= 0) {
        return ErrorCode::None;
    }

    const int32 count = context.InputInt(SecondInput, 0);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        bool closest = false;
        if (count > 0 && !state.ranks.IsEmpty()) {
            const PlumeParticleId particle = InputParticle(context, row);
            const usize found = algo::LowerBound(
                state.ranks.View(), particle,
                [](const CameraPortRank& rank, const PlumeParticleId& key) noexcept {
                    return ParticleLess(rank.particle, key);
                });
            closest = found < state.ranks.Size() &&
                      SameParticle(state.ranks[found].particle, particle) &&
                      state.ranks[found].rank < static_cast<uint32>(count);
        }

        context.SetOutputInt(0, row, closest ? CameraPortVmTrue : CameraPortVmFalse);
    }

    return ErrorCode::None;
}

// UE CalculateParticleDistances: (위치 − 카메라 위치)의 길이 제곱(float)을 넣는다.
// RequiresSerial이라 행 차례대로 한 스레드에서 넣는다(PUD328).
ErrorCode CalculateParticleDistancesRows(const PlumeVmExternalContext& context) noexcept {
    CameraPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float dx = context.InputFloat(SecondInput, row) - state.cameraLocation.x;
        const float dy = context.InputFloat(SecondInput + 1, row) - state.cameraLocation.y;
        const float dz = context.InputFloat(SecondInput + 2, row) - state.cameraLocation.z;
        const float squared = dx * dx + dy * dy + dz * dz;
        CameraPortDistance distance;
        distance.particle = InputParticle(context, row);
        distance.distanceSquared = static_cast<double>(squared);
        if (auto pushed = state.pendingDistances.TryPushBack(distance); !pushed) {
            WarnAppendFailure(state);
        }
    }

    return ErrorCode::None;
}

struct CameraFunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr CameraFunctionShape CameraBindShapes[] = {
    {camera_names::GetFieldOfView, 0, camera_names::FieldOfViewOutputs, &GetFieldOfViewRows},
    {camera_names::GetCameraProperties, 0, camera_names::CameraPropertiesOutputs,
     &GetCameraPropertiesRows},
    {camera_names::QueryClosestParticles, camera_names::QueryClosestInputs,
     camera_names::QueryClosestOutputs, &QueryClosestParticlesRows},
    {camera_names::CalculateParticleDistances, camera_names::CalculateDistancesInputs, 0,
     &CalculateParticleDistancesRows},
    {camera_names::GetSplitscreenInfo, 0, camera_names::SplitscreenOutputs,
     &GetSplitscreenInfoRows},
};

// 이 초기화에서 카메라 경고를 아직 남기지 않았으면 표지를 세우고 참이다(한 초기화에 카메라 경고는
// 한 줄 — 9.18.4절).
bool FirstCameraWarning(CameraPortInstanceData& state) noexcept {
    if (state.warnedNoCamera) {
        return false;
    }

    state.warnedNoCamera = true;
    return true;
}

Vec3 SimulationPosition(const Vec3d& world, const Vec3d& tileOrigin) noexcept {
    // UE FNiagaraLWCConverter::ConvertWorldToSimulationPosition: FVector3f(World − SystemWorldPos).
    const Vec3d relative = world - tileOrigin;
    return Vec3(static_cast<float>(relative.x), static_cast<float>(relative.y),
                static_cast<float>(relative.z));
}

} // namespace

CameraPortRuntime::CameraPortRuntime(Allocator& allocator, int32 playerControllerIndex,
                                     bool requireCurrentFrameData) noexcept
    : allocator_(&allocator), playerControllerIndex_(playerControllerIndex),
      requireCurrentFrameData_(requireCurrentFrameData) {
}

Result<void>
CameraPortRuntime::InitInstance(void* data,
                                const PlumePortInstanceContext& context) const noexcept {
    CameraPortInstanceData* state = ConstructAt<CameraPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    return Result<void>::Success();
}

void CameraPortRuntime::DestroyInstance(void* data,
                                        const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<CameraPortInstanceData*>(data));
}

bool CameraPortRuntime::ReadPlayerCamera(CameraPortInstanceData& state,
                                         const PlumeWorldSubsystem& plume,
                                         const Vec3d& tileOrigin) const noexcept {
    World* world = plume.GetWorld();
    const GameplayWorldSubsystem* gameplay =
        world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (gameplay == nullptr) {
        return false;
    }

    // 등록 차례로 local player와 이은 PlayerController만 센다(UE GetLocalPlayer() != nullptr). AI
    // Controller는 With<PlayerController>가 실패해 건너뛴다. 음수·범위 밖 번호는 맞는 것이 없다(UE
    // GetNumPlayerControllers 앞 검사와 결과가 같다).
    int32 localIndex = 0;
    for (const ObjectHandle controller : gameplay->Controllers()) {
        struct LocalController {
            bool local = false;
            ObjectHandle director;
            Vec2 viewportSize;
        };

        auto read =
            world->With<PlayerController>(controller, [](PlayerController& player) noexcept {
                LocalController value;
                value.local = player.IsLocalController() && !player.PlayerHandle().IsNull();
                value.director = player.CameraDirectorHandle();
                if (const PlayerSceneView* view = player.SceneView()) {
                    value.viewportSize = view->rectSize;
                }

                return value;
            });
        if (!read || !read.Value().local) {
            continue;
        }

        if (localIndex != playerControllerIndex_) {
            ++localIndex;
            continue;
        }

        struct DirectorView {
            Vec3d location;
            Rotator<double> rotation;
            double fov = 0.0;
        };

        auto view =
            read.Value().director.IsNull()
                ? Result<DirectorView>::Failure(ErrorCode::NotFound)
                : world->With<CameraDirector>(
                      read.Value().director, [](CameraDirector& director) noexcept {
                          // UE GetFOVAngle: LockedFOV가 없어 cache 값이다(9.18.4절).
                          return DirectorView{director.View().location, director.View().rotation,
                                              director.View().fov};
                      });
        if (!view) {
            if (FirstCameraWarning(state)) {
                Log::Warning(LogEnginePlume,
                             "Plume port CameraPort of system {System} found no CameraDirector for "
                             "local player {Index}",
                             state.instance->SystemName(), playerControllerIndex_);
            }

            return false;
        }

        state.cameraLocation = SimulationPosition(view.Value().location, tileOrigin);
        state.cameraRotation = view.Value().rotation;
        state.cameraFov = static_cast<float>(view.Value().fov);
        state.nearClipPlane = static_cast<float>(CameraViewInfo::GlobalPerspectiveNearClipPlane);
        state.viewportSize = read.Value().viewportSize;
        state.splitScreen = PlumeSplitScreenType::None;
        return true;
    }

    return false;
}

bool CameraPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                     float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    CameraPortInstanceData& state = *static_cast<CameraPortInstanceData*>(data);

    // 1·2: 이번 프레임에 넣은 거리를 꺼내 가까운 차례로 안정 정렬하고 순위 표를 만든다.
    Array<CameraPortDistance> taken = Move(state.pendingDistances);
    state.pendingDistances = Move(state.sortedDistances);
    state.sortedDistances = Move(taken);
    state.pendingDistances.Clear();
    for (usize index = 0; index < state.sortedDistances.Size(); ++index) {
        state.sortedDistances[index].order = static_cast<uint32>(index);
    }

    algo::Sort(state.sortedDistances.View(), &CloserFirst);
    BuildRanks(state);

    // 3: 카메라를 찾는다(9.18.4절 — 앞에서 얻으면 뒤는 보지 않는다).
    const PlumeWorldSubsystem* plume = PlumeWorldSubsystem::FromInstance(*context.instance);
    if (plume == nullptr) {
        if (FirstCameraWarning(state)) {
            Log::Warning(LogEnginePlume,
                         "Plume port CameraPort of system {System} has no World; its functions "
                         "return defaults",
                         context.instance->SystemName());
        }
    } else {
        const Vec3d tileOrigin =
            Vec3d(context.instance->LwcTile()) * static_cast<double>(PlumeLwcTileSize);
        if (ReadPlayerCamera(state, *plume, tileOrigin)) {
            return false;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (const PlumeEditorView* editor = plume->EditorView()) {
            state.cameraLocation = SimulationPosition(editor->location, tileOrigin);
            state.cameraRotation = editor->rotation;
            state.cameraFov = static_cast<float>(editor->fov);
            state.nearClipPlane =
                static_cast<float>(CameraViewInfo::GlobalPerspectiveNearClipPlane);
            state.viewportSize = editor->viewportSize;
            return false;
        }
#endif

        if (FirstCameraWarning(state)) {
            Log::Warning(LogEnginePlume,
                         "Plume port CameraPort of system {System} found no camera; camera values "
                         "are zero",
                         context.instance->SystemName());
        }
    }

    // 4: 위치·회전·FOV만 0이다(UE 205–209 — viewport 크기·near clip·분할 화면은 남는다).
    state.cameraLocation = Vec3::Zero();
    state.cameraRotation = Rotator<double>();
    state.cameraFov = 0.0f;
    return false;
}

Result<PlumeVmBoundExternal> CameraPortRuntime::Bind(const PlumePortBindInfo& info,
                                                     void* data) const noexcept {
    if (data == nullptr || info.functionVersion != camera_names::FunctionVersion ||
        !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const CameraFunctionShape& shape : CameraBindShapes) {
        if (info.function == shape.name && info.inputCount == shape.inputs &&
            info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(
                PlumeVmBoundExternal{shape.function, data});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

PlumePortTickGroups CameraPortRuntime::TickGroups(const void* data) const noexcept {
    (void)data;
    PlumePortTickGroups groups;
    if (requireCurrentFrameData_) {
        groups.first = PlumeLateUpdatePhase;
    }

    return groups;
}

} // namespace rocks
