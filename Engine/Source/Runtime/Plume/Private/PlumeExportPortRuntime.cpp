#include "PlumeAllocator.h"
#include "PlumeExportInstanceData.h"
#include "PlumeExportPortNames.h"
#include "PlumeExportPortRuntime.h"
#include "PlumeLog.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Fatal.h>
#include <Plume/IPlumeParticleCallbackHandler.generated.h>
#include <Plume/PlumeBasicParticleData.generated.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeUserObjectBinding.h>
#include <Plume/PlumeUserObjectValue.h>
#include <PlumeVm/PlumeVmExternal.h>

// Export 포트 실행 객체·VM 함수·미룬 호출 본문이다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.2·9.15.4·9.15.5절 — UE UNiagaraDataInterfaceExport).
namespace rocks {

namespace {

namespace export_names = plume_export_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 ExportVmTrue = -1;
constexpr int32 ExportVmFalse = 0;
// 입력 차례: Store Data, Position xyz, Size, Velocity xyz.
constexpr uint32 StoreDataInput = 0;
constexpr uint32 PositionInput = 1;
constexpr uint32 SizeInput = 4;
constexpr uint32 VelocityInput = 5;
constexpr uint32 ExportedOutput = 0;
// handler 함수 인자 차례다(9.15.3절).
constexpr usize DataArgument = 0;
constexpr usize SystemArgument = 1;
constexpr usize OffsetArgument = 2;
constexpr StringView ReceiveFunction = "ReceiveParticleData";

PlumeExportInstanceData& ExportStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<PlumeExportInstanceData*>(context.UserData());
}

// 행 차례대로 모은다(UE는 MPSC 큐 — RequiresSerial이라 행 차례가 결정적이다, PUD309).
ErrorCode ExportRows(const PlumeVmExternalContext& context) noexcept {
    PlumeExportInstanceData& state = ExportStateOf(context);
    const bool hasHandler = !state.handler.IsNull();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (!hasHandler || context.InputInt(StoreDataInput, row) == ExportVmFalse) {
            context.SetOutputInt(ExportedOutput, row, ExportVmFalse);
            continue;
        }

        // UE (FVector) 변환: float 성분을 double로 넓힌다.
        PlumeBasicParticleData particle;
        particle.position = Vec3d(context.InputFloat(PositionInput, row),
                                  context.InputFloat(PositionInput + 1, row),
                                  context.InputFloat(PositionInput + 2, row));
        particle.size = context.InputFloat(SizeInput, row);
        particle.velocity = Vec3d(context.InputFloat(VelocityInput, row),
                                  context.InputFloat(VelocityInput + 1, row),
                                  context.InputFloat(VelocityInput + 2, row));
        if (auto pushed = state.gathered.TryPushBack(particle); !pushed) {
            return pushed.Error();
        }

        context.SetOutputInt(ExportedOutput, row, ExportVmTrue);
    }

    return ErrorCode::None;
}

// 미룬 호출이 잡는 값이다(인스턴스를 가리키지 않는다 — 9.15.5절).
struct ExportDelivery {
    Array<PlumeBasicParticleData> data;
    ObjectHandle handler;
    AssetId system;
    Vec3d offset;

    void operator()(const PlumePortCallContext& context) const noexcept;
};

void ExportDelivery::operator()(const PlumePortCallContext& context) const noexcept {
    if (context.objects == nullptr) {
        platform::Fatal("Plume export port delivery has no object registry");
    }

    const usize count = data.Size();
    // 1. 시스템 자산(UE Invalid system handle).
    if (system.IsNull()) {
        Log::Warning(LogPlume,
                     "Plume export port: the effect has no system asset; {Count} particles dropped",
                     count);
        return;
    }

    // 2. handler(UE Invalid CallbackHandler — 지워진 handler를 가리킨 채 효과가 돌면 tick마다 값이
    // 모이므로 경고는 handler마다 한 번).
    ObjectRegistry& objects = *context.objects;
    const ObjectAccessContext access = objects.OwnerAccess();
    auto type = objects.AcquireType(access, handler);
    if (!type) {
        if (context.calls == nullptr || context.calls->WarnOnce(handler)) {
            Log::Warning(
                LogPlume,
                "Plume export port: the callback handler is gone; {Count} particles dropped",
                count);
        }

        return;
    }

    // 3. interface(handler마다 경고 한 번 — PUD307).
    const TypeId contract = GeneratedType<IPlumeParticleCallbackHandler>::Id();
    if (type.Value().FindInterface(contract) == nullptr) {
        if (context.calls == nullptr || context.calls->WarnOnce(handler)) {
            Log::Warning(LogPlume,
                         "Plume export port: {Class} does not implement "
                         "IPlumeParticleCallbackHandler; particle data dropped",
                         type.Value().Name());
        }

        return;
    }

    // 4. 리플렉션 함수 호출(C++·Sparks 같은 길 — PUD306).
    auto fail = [count](ErrorCode error) noexcept {
        Log::Warning(LogPlume,
                     "Plume export port: the callback handler call failed ({Error}); {Count} "
                     "particles dropped",
                     ErrorCodeName(error), count);
    };

    auto function = objects.Types().FindFunctionByName(contract, ReceiveFunction);
    if (!function) {
        fail(function.Error());
        return;
    }

    SoftObjectRef<PlumeSystem> systemRef(detail::PlumeAllocator());
    if (auto assigned = systemRef.TryAssign(system, StringView()); !assigned) {
        fail(assigned.Error());
        return;
    }

    FunctionCall call(objects.ObjectAllocator(), Move(function.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        fail(prepared.Error());
        return;
    }

    if (auto set = call.SetArgumentValue(DataArgument, data); !set) {
        fail(set.Error());
        return;
    }

    if (auto set = call.SetArgumentValue(SystemArgument, systemRef); !set) {
        fail(set.Error());
        return;
    }

    if (auto set = call.SetArgumentValue(OffsetArgument, offset); !set) {
        fail(set.Error());
        return;
    }

    if (auto called = call.Invoke(objects, access, handler); !called) {
        fail(called.Error());
        return;
    }

    if (call.FunctionError() != ErrorCode::None) {
        fail(call.FunctionError());
    }
}

// 저장소 번호를 풀고 판을 적는다.
void ExportResolve(PlumeExportInstanceData& state, const PlumeParameterStore& users) noexcept {
    state.reader.ResolveUsers(users, Span<int32>(&state.userIndex, 1));
    state.userLayout = users.LayoutVersion();
}

} // namespace

PlumeExportPortRuntime::PlumeExportPortRuntime(String handlerName) noexcept
    : handlerName_(Move(handlerName)) {
}

Result<void>
PlumeExportPortRuntime::InitInstance(void* data,
                                     const PlumePortInstanceContext& context) const noexcept {
    PlumeExportInstanceData* state =
        ConstructAt<PlumeExportInstanceData>(data, detail::PlumeAllocator());
    auto fail = [state](ErrorCode error) noexcept {
        DestroyAt(state);
        return Result<void>::Failure(error);
    };

    String label(detail::PlumeAllocator());
    if (auto named = label.TryAppend(context.instance->SystemName()); !named) {
        return fail(named.Error());
    }

    if (auto named = label.TryAppend(" export port"); !named) {
        return fail(named.Error());
    }

    // 리더 규칙(이름 대소문자 무시·타입 같음·빈 이름 경고 없음 — PUD236)으로 User 저장소 선언을
    // 본다. handler는 World 객체다(PUD314).
    const PlumeUserObjectBinding binding{handlerName_.View(), PlumeTypes::Object,
                                         PlumeObjectSpace::World};
    const PlumeParameterStore& users = context.instance->Users();
    if (auto built = state->reader.Build(Span<const PlumeUserObjectBinding>(&binding, 1), users,
                                         label.View());
        !built) {
        return fail(built.Error());
    }

    ExportResolve(*state, users);
    return Result<void>::Success();
}

void PlumeExportPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    // 남은 모음은 버린다(UE instance data 소멸도 큐를 버린다). 넣은 호출은 보관함에 남는다.
    DestroyAt(static_cast<PlumeExportInstanceData*>(data));
}

bool PlumeExportPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                          float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    auto& state = *static_cast<PlumeExportInstanceData*>(data);
    const PlumeParameterStore& users = context.instance->Users();
    if (users.LayoutVersion() != state.userLayout) {
        ExportResolve(state, users);
    }

    // UE PerInstanceTick처럼 매 tick 다시 읽는다. 살아 있는지는 전달 때 본다(PUD310).
    const PlumeUserObjectValue value =
        state.reader.ReadValue(&users, Span<const int32>(&state.userIndex, 1), 0);
    state.handler = value.handle;
    if (!value.wrongSpace) {
        state.warnedAsset = ObjectHandle{};
    } else if (value.stored != state.warnedAsset) {
        // 에셋 값(기본 객체·SetObject)은 handler가 될 수 없다(전달은 World Registry로 푼다).
        state.warnedAsset = value.stored;
        Log::Warning(LogPlume,
                     "Plume export port {System}: {Name} holds an asset object; the callback "
                     "handler must be a World object",
                     context.instance->SystemName(), state.reader.NameAt(0));
    }

    return false;
}

bool PlumeExportPortRuntime::TickInstancePostSimulate(void* data,
                                                      const PlumePortInstanceContext& context,
                                                      float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    auto& state = *static_cast<PlumeExportInstanceData*>(data);
    if (state.gathered.IsEmpty()) {
        return false;
    }

    if (context.deferred == nullptr) {
        platform::Fatal("Plume export port post tick has no deferred call list");
    }

    const usize count = state.gathered.Size();
    const Vec3 tile = context.instance->LwcTile();
    const double tileSize = static_cast<double>(PlumeLwcTileSize);
    ExportDelivery delivery{Move(state.gathered), state.handler, context.instance->SystemAsset(),
                            Vec3d(tile.x * tileSize, tile.y * tileSize, tile.z * tileSize)};
    // 옮긴 뒤 모음은 같은 allocator의 빈 배열이다(다음 tick이 쓴다).
    auto made = Function<void(const PlumePortCallContext&)>::TryCreate(detail::PlumeAllocator(),
                                                                       Move(delivery));
    if (!made) {
        Log::Error(LogPlume,
                   "Plume export port of system {System} could not queue its particle data "
                   "({Error}); {Count} particles dropped",
                   context.instance->SystemName(), ErrorCodeName(made.Error()), count);
        return false;
    }

    if (auto pushed = context.deferred->Push(Move(made.Value())); !pushed) {
        Log::Error(LogPlume,
                   "Plume export port of system {System} could not queue its particle data "
                   "({Error}); {Count} particles dropped",
                   context.instance->SystemName(), ErrorCodeName(pushed.Error()), count);
    }

    return false;
}

Result<PlumeVmBoundExternal> PlumeExportPortRuntime::Bind(const PlumePortBindInfo& info,
                                                          void* data) const noexcept {
    const bool known = info.function == export_names::ExportParticleData ||
                       info.function == export_names::StoreParticleData;
    if (data == nullptr || !known || info.functionVersion != 0 || !info.specifiers.IsEmpty() ||
        info.inputCount != export_names::Inputs || info.outputCount != export_names::Outputs) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{&ExportRows, data});
}

} // namespace rocks
