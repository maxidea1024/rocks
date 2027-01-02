#include <ScriptRendering/ScriptRenderingBridge.h>

#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptRenderingSystem.generated.h>
#include <ScriptWorld/ScriptRenderingSystem.h>
#include <SparksVm/VmBuffer.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include "ScriptRenderingAllocator.h"
#include "ScriptRenderingLog.h"

// Sparks 렌더링 bridge 구현이다(Docs/Design/RenderTargetTexture 13장).
namespace rocks {

namespace {

// 창 자리다. 수신자가 Ref 0이고 다른 Ref 인자는 1이다. Scalar와 Buf 인자는 0부터다.
constexpr usize ReceiverRef = 0;
constexpr usize ArgumentRef = 1;
constexpr usize FormatScalar = 2;
constexpr usize ColorScalars = 4;
// null일 수 있는 수와 색의 결과는 있음 표시 하나와 값이다.
constexpr usize OptionalTagScalars = 1;
// 번호 = 세대 << 칸 bit | 칸이다. 세대 32 bit와 함께 host 값의 번호 48 bit를 채운다.
constexpr uint32 HoldSlotBits = 16;
constexpr uint64 HoldSlotMask = (uint64(1) << HoldSlotBits) - 1;
static_assert(ScriptRenderingMaxHolds == uint32(1) << HoldSlotBits &&
                  ((uint64(NumericLimits<uint32>::Max()) << HoldSlotBits) | HoldSlotMask) ==
                      ScriptHostValueIndexMask,
              "a held slot and its generation must fill the host value index");
// Warning 원인 문장의 크기다.
constexpr usize FailureReasonBytes = 192;

uint64 IndexOfHold(SlotHandle slot) noexcept {
    return (uint64(slot.generation) << HoldSlotBits) | slot.index;
}

SlotHandle HoldOfIndex(uint64 index) noexcept {
    return SlotHandle{static_cast<uint32>(index & HoldSlotMask),
                      static_cast<uint32>(index >> HoldSlotBits)};
}

double NumberAt(Span<const uint64> scalars, usize at) noexcept {
    return platform::BitCast<double>(scalars[at]);
}

LinearColor ColorAt(Span<const uint64> scalars) noexcept {
    return LinearColor(
        static_cast<float>(NumberAt(scalars, 0)), static_cast<float>(NumberAt(scalars, 1)),
        static_cast<float>(NumberAt(scalars, 2)), static_cast<float>(NumberAt(scalars, 3)));
}

// 컬렉션 부름이 실패한 까닭이다.
void DescribeCollectionError(ErrorCode error, StringView parameter,
                             StringBuilderBase& why) noexcept {
    if (error == ErrorCode::NotFound) {
        why.AppendFormat("the collection has no parameter '{}'", parameter);
    } else if (error == ErrorCode::TypeMismatch) {
        why.AppendFormat("the collection parameter '{}' has another type", parameter);
    } else {
        why.AppendFormat("the collection parameter '{}' could not be used ({})", parameter,
                         ErrorCodeName(error));
    }
}

// 컬렉션의 지금 값을 `float?`나 `Color?` 결과 칸에 쓴다. 읽지 못하면 칸은 그대로다.
ErrorCode ReadCollectionValue(const ParameterCollectionSubsystem& values, AssetId collection,
                              Name parameter, bool vector, Span<uint64> out) noexcept {
    if (vector) {
        auto read = values.GetVector(collection, parameter);
        if (!read) {
            return read.Error();
        }

        const LinearColor& color = read.Value();
        const float channels[ColorScalars] = {color.r, color.g, color.b, color.a};
        for (usize at = 0; at < ColorScalars; ++at) {
            out[OptionalTagScalars + at] =
                platform::BitCast<uint64>(static_cast<double>(channels[at]));
        }
    } else {
        auto read = values.GetScalar(collection, parameter);
        if (!read) {
            return read.Error();
        }

        out[OptionalTagScalars] = platform::BitCast<uint64>(static_cast<double>(read.Value()));
    }

    out[0] = 1;
    return ErrorCode::None;
}

// 크기 인자를 엔진 크기로 바꾼다. 범위 밖이면 원인을 남기고 거짓이다(64비트 값을 잘라 다른 크기로
// 만들지 않는다).
bool ReadTargetSize(Span<const uint64> scalars, RenderTargetShape& shape,
                    StringBuilderBase& why) noexcept {
    const int64 width = static_cast<int64>(scalars[0]);
    const int64 height = static_cast<int64>(scalars[1]);
    const int64 limit = RenderTargetTextureMaxSize;
    if (width < 1 || width > limit || height < 1 || height > limit) {
        why.AppendFormat("the size {} x {} is outside 1 to {}", width, height, limit);
        return false;
    }

    shape.sizeX = static_cast<uint32>(width);
    shape.sizeY = static_cast<uint32>(height);
    return true;
}

// 유지 자원을 칸에 넣는다. 상한을 넘으면 CapacityExceeded다.
template <class Hold>
Result<SlotHandle> KeepHoldSlot(SlotArray<Hold>& holds, const Hold& hold) noexcept {
    auto kept = holds.Size() < ScriptRenderingMaxHolds
                    ? holds.TryAdd(hold)
                    : Result<SlotHandle>::Failure(ErrorCode::CapacityExceeded);
    if (kept && kept.Value().index > HoldSlotMask) {
        // 세대를 다 쓴 칸은 다시 쓰지 않으므로 번호가 살아 있는 수를 넘을 수 있다.
        (void)holds.TryRemove(kept.Value());
        kept = Result<SlotHandle>::Failure(ErrorCode::CapacityExceeded);
    }

    return kept;
}

// 유지 자원을 칸에 넣고 host 값을 돌려준다. 칸이 없으면 원인을 남기고 0이다.
template <class Hold>
uint64 KeepHold(SlotArray<Hold>& holds, const Hold& hold, ScriptHostValueKind kind,
                StringBuilderBase& why) noexcept {
    auto kept = KeepHoldSlot(holds, hold);
    if (!kept) {
        why.Append(kept.Error() == ErrorCode::CapacityExceeded
                       ? StringView("scripts already hold too many of them")
                       : StringView("out of memory"));
        return 0;
    }

    return MakeScriptHostValue(kind, IndexOfHold(kept.Value()));
}

} // namespace

const ScriptRenderingBridge::FunctionInfo&
ScriptRenderingBridge::InfoOf(Function function) noexcept {
    // Function 순서다. 서술자는 수신자 `x` Ref, 유지 자원 인자 `?<x>` Ref, 정수 `i64`와 enum `e`
    // Scalar, 실수 `f64` Scalar, 색 `c` Scalar 4, 문자열 `s` Buf다. 결과 `?<f64>`와 `?<c>`는 있음
    // 표시가 앞에 붙은 Scalar다.
    static constexpr FunctionInfo Functions[] = {
        {Owner::System,
         {0x53524e44ull, 0x4352455401ull},
         "World.Rendering.CreateRenderTarget",
         "CreateRenderTarget",
         "x,i64,i64,e>?<x>",
         "(width: int, height: int, format: RenderTargetTextureFormat): RenderTarget?"},
        {Owner::System,
         {0x53524e44ull, 0x4f50454e01ull},
         "World.Rendering.OpenRenderTarget",
         "OpenRenderTarget",
         "x,x>?<x>",
         "(asset: RenderTargetTexture2D): RenderTarget?"},
        {Owner::System,
         {0x53524e44ull, 0x434d415401ull},
         "World.Rendering.CreateMaterial",
         "CreateMaterial",
         "x,x>?<x>",
         "(parent: MaterialBase): DynamicMaterial?"},
        {Owner::Collections,
         {0x53524e44ull, 0x5343534c01ull},
         "World.Rendering.SetCollectionScalar",
         "SetCollectionScalar",
         "x,x,s,f64>void",
         "(collection: ParameterCollection, name: string, value: float)"},
        {Owner::Collections,
         {0x53524e44ull, 0x5343564301ull},
         "World.Rendering.SetCollectionVector",
         "SetCollectionVector",
         "x,x,s,c>void",
         "(collection: ParameterCollection, name: string, value: Color)"},
        {Owner::Collections,
         {0x53524e44ull, 0x4743534c01ull},
         "World.Rendering.GetCollectionScalar",
         "GetCollectionScalar",
         "x,x,s>?<f64>",
         "(collection: ParameterCollection, name: string): float?"},
        {Owner::Collections,
         {0x53524e44ull, 0x4743564301ull},
         "World.Rendering.GetCollectionVector",
         "GetCollectionVector",
         "x,x,s>?<c>",
         "(collection: ParameterCollection, name: string): Color?"},
        {Owner::Collections,
         {0x53524e44ull, 0x52434f4c01ull},
         "World.Rendering.ResetCollection",
         "ResetCollection",
         "x,x>void",
         "(collection: ParameterCollection)"},
        {Owner::Collections,
         {0x53524e44ull, 0x4943525901ull},
         "World.Rendering.IsCollectionReady",
         "IsCollectionReady",
         "x,x>b",
         "(collection: ParameterCollection): bool"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x5744544801ull},
         "RenderTarget.Width",
         "Width",
         "x>i64",
         "(): int"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x4847485401ull},
         "RenderTarget.Height",
         "Height",
         "x>i64",
         "(): int"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x4952445901ull},
         "RenderTarget.IsReady",
         "IsReady",
         "x>b",
         "(): bool"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x5253495a01ull},
         "RenderTarget.Resize",
         "Resize",
         "x,i64,i64>void",
         "(width: int, height: int)"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x434c455201ull},
         "RenderTarget.Clear",
         "Clear",
         "x,c>void",
         "(color: Color)"},
        {Owner::RenderTarget,
         {0x53524e44ull, 0x4452415701ull},
         "RenderTarget.Draw",
         "Draw",
         "x,?<x>>void",
         "(material: DynamicMaterial?)"},
        {Owner::Material,
         {0x53524e44ull, 0x5353434c01ull},
         "DynamicMaterial.SetScalar",
         "SetScalar",
         "x,s,f64>void",
         "(name: string, value: float)"},
        {Owner::Material,
         {0x53524e44ull, 0x5356454301ull},
         "DynamicMaterial.SetVector",
         "SetVector",
         "x,s,c>void",
         "(name: string, value: Color)"},
        {Owner::Material,
         {0x53524e44ull, 0x5354455801ull},
         "DynamicMaterial.SetTexture",
         "SetTexture",
         "x,s,x>void",
         "(name: string, texture: Texture)"},
        {Owner::Material,
         {0x53524e44ull, 0x5354475401ull},
         "DynamicMaterial.SetRenderTarget",
         "SetRenderTarget",
         "x,s,?<x>>void",
         "(name: string, target: RenderTarget?)"},
    };
    static_assert(sizeof(Functions) / sizeof(Functions[0]) == static_cast<usize>(Function::Count));
    return Functions[static_cast<usize>(function)];
}

ScriptRenderingBridge::ScriptRenderingBridge(ScriptAssetBridge& assets) noexcept
    : assets_(&assets), targets_(detail::ScriptRenderingAllocator()),
      materials_(detail::ScriptRenderingAllocator()) {
}

ScriptSessionExtension ScriptRenderingBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptRenderingBridge::Install};
}

Result<void> ScriptRenderingBridge::Install(void* context, ScriptSession& session,
                                            ScriptRuntime& runtime,
                                            StringBuilderBase& reason) noexcept {
    ScriptRenderingBridge& bridge = *static_cast<ScriptRenderingBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        reason.Append("the script rendering bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 에셋 인자는 에셋 bridge의 값이다.
    if (bridge.assets_->Session() != &session) {
        reason.Append("the script rendering bridge needs the script asset bridge installed first "
                      "in the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    for (uint8 at = 0; at < static_cast<uint8>(Function::Count); ++at) {
        const FunctionInfo& info = InfoOf(static_cast<Function>(at));
        ScriptHostFunctionDesc desc;
        desc.owner = info.owner == Owner::RenderTarget ? TypeId(ScriptRenderTargetTypeId)
                     : info.owner == Owner::Material   ? TypeId(ScriptDynamicMaterialTypeId)
                                                       : TypeIdOf<ScriptRenderingSystem>();
        desc.id = info.id;
        desc.name = info.name;
        desc.context = &bridge;
        desc.bind = &ScriptRenderingBridge::Bind;
        desc.call = &ScriptRenderingBridge::Call;
        desc.access = ScriptAccess::World;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.AppendFormat("the host function '{}' could not be defined ({})", desc.name,
                                ErrorCodeName(defined.Error()));
            return defined;
        }
    }

    ScriptHostValueOps targetOps;
    targetOps.release = &ScriptRenderingBridge::ReleaseTarget;
    ScriptHostValueOps materialOps;
    materialOps.release = &ScriptRenderingBridge::ReleaseMaterial;
    auto registered =
        runtime.RegisterHostValueKind(ScriptHostValueKind::RenderTarget,
                                      &ScriptRenderingBridge::IsTargetAlive, &bridge, targetOps);
    if (registered) {
        registered = runtime.RegisterHostValueKind(ScriptHostValueKind::DynamicMaterial,
                                                   &ScriptRenderingBridge::IsMaterialAlive, &bridge,
                                                   materialOps);
    }

    if (!registered) {
        reason.AppendFormat("the rendering host value kinds could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    // 다시 묶을 때 옛 World의 칸을 버린다. VM이 끝난 session의 유지 자원을 이미 놓았고, 옛 World의
    // render target과 머티리얼은 그 World와 함께 끝났다.
    bridge.targets_.Clear();
    bridge.materials_.Clear();
    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScriptRenderingBridge::Bind(void*, StringView name, StringView descriptor,
                                           TypeId typeArgument,
                                           StringBuilderBase& reason) noexcept {
    // 참조 이름은 schema 타입 이름과 멤버다. 주인과 ID는 링크가 이미 맞췄으므로 멤버만 본다.
    StringView member = name;
    for (usize at = name.ByteCount(); at > 0; --at) {
        if (name.Data()[at - 1] == '.') {
            member = name.SliceBytes(at, name.ByteCount() - at);
            break;
        }
    }

    for (uint8 at = 0; at < static_cast<uint8>(Function::Count); ++at) {
        const FunctionInfo& info = InfoOf(static_cast<Function>(at));
        if (info.member != member) {
            continue;
        }

        if (typeArgument != TypeId{} || descriptor != info.descriptor) {
            reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' {}", name,
                                descriptor, info.descriptor, info.signature);
            return Result<uint64>::Failure(ErrorCode::TypeMismatch);
        }

        return Result<uint64>::Success(at);
    }

    reason.AppendFormat("the script rendering bridge has no host function named '{}'", name);
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

sparks::VmFaultKind ScriptRenderingBridge::Call(void* context, uint64 function,
                                                sparks::VmHostCall& call) noexcept {
    ScriptRenderingBridge& bridge = *static_cast<ScriptRenderingBridge*>(context);
    if (bridge.session_ == nullptr || function >= static_cast<uint64>(Function::Count) ||
        call.Refs().IsEmpty()) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 정했다
    }

    const auto kind = static_cast<Function>(function);
    switch (InfoOf(kind).owner) {
    case Owner::System:
        return bridge.CallCreate(kind, call);
    case Owner::Collections:
        return bridge.CallCollection(kind, call);
    case Owner::RenderTarget:
        return bridge.CallTarget(kind, call);
    case Owner::Material:
        return bridge.CallMaterial(kind, call);
    }

    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptRenderingBridge::CallCreate(Function function,
                                                      sparks::VmHostCall& call) noexcept {
    const bool made = function == Function::CreateRenderTarget;
    if (made ? call.Scalars().Size() <= FormatScalar : call.Refs().Size() <= ArgumentRef) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    StringBuilder<FailureReasonBytes> why(detail::ScriptRenderingAllocator());
    uint64 value = 0;
    if (made) {
        value = CreateTarget(call.Scalars(), why);
    } else {
        AssetId asset;
        if (!AssetArgument(function, call.Refs()[ArgumentRef], asset)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        value = function == Function::OpenRenderTarget ? OpenTarget(asset, why)
                                                       : CreateMaterial(asset, why);
    }

    // 결과 창이 인자 창과 겹치므로 인자를 다 읽은 뒤 쓴다.
    call.Refs()[0] = value;
    if (value == 0) {
        Fail(function, why.View());
    }

    return sparks::VmFaultKind::None;
}

uint64 ScriptRenderingBridge::CreateTarget(Span<const uint64> scalars,
                                           StringBuilderBase& why) noexcept {
    RenderTargetShape shape;
    if (!ReadTargetSize(scalars, shape, why)) {
        return 0;
    }

    // 스크립트의 case 번호는 순번이고, 이 enum은 값이 순번과 같다.
    if (scalars[FormatScalar] > static_cast<uint64>(RenderTargetTextureFormat::R32Uint)) {
        why.AppendFormat("{} is not a render target format", scalars[FormatScalar]);
        return 0;
    }

    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        why.Append("the script session is not bound to a World with a render scene");
        return 0;
    }

    RenderTargetTextureDesc desc;
    desc.sizeX = shape.sizeX;
    desc.sizeY = shape.sizeY;
    desc.format = static_cast<RenderTargetTextureFormat>(scalars[FormatScalar]);
    auto created = scene->RenderTargets().Create(desc);
    if (!created) {
        why.AppendFormat("the render target could not be created ({})",
                         ErrorCodeName(created.Error()));
        return 0;
    }

    const uint64 value = KeepHold(targets_, TargetHold{created.Value(), shape.sizeX, shape.sizeY},
                                  ScriptHostValueKind::RenderTarget, why);
    if (value == 0) {
        (void)scene->RenderTargets().Release(created.Value());
    }

    return value;
}

Result<uint64> ScriptRenderingBridge::HoldTarget(const RenderTargetRef& target) noexcept {
    using ValueResult = Result<uint64>;
    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        return ValueResult::Failure(ErrorCode::NotReady);
    }

    if (auto added = scene->RenderTargets().AddUser(target); !added) {
        return ValueResult::Failure(added.Error());
    }

    TargetHold hold;
    hold.target = target;
    // 렌더 연결이 없을 때 답할 크기다. 아직 읽지 않은 에셋이면 모른다.
    if (auto shape = scene->RenderTargets().FindShape(target)) {
        hold.authoredWidth = shape.Value().sizeX;
        hold.authoredHeight = shape.Value().sizeY;
    }

    auto kept = KeepHoldSlot(targets_, hold);
    if (!kept) {
        (void)scene->RenderTargets().Release(target);
        return ValueResult::Failure(kept.Error());
    }

    return ValueResult::Success(
        MakeScriptHostValue(ScriptHostValueKind::RenderTarget, IndexOfHold(kept.Value())));
}

uint64 ScriptRenderingBridge::OpenTarget(AssetId asset, StringBuilderBase& why) noexcept {
    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        why.Append("the script session is not bound to a World with a render scene");
        return 0;
    }

    if (auto added = scene->RenderTargets().AddUser(asset); !added) {
        why.AppendFormat("the render target asset could not be used ({})",
                         ErrorCodeName(added.Error()));
        return 0;
    }

    TargetHold hold;
    hold.target = asset;
    // 렌더 캐시가 에셋을 읽기 전이거나 렌더 연결이 없을 때 답할 크기다. 상주하지 않은 에셋이면
    // 모른다.
    AssetManager* const manager = assets_->Assets();
    if (manager != nullptr) {
        if (auto lease = manager->AcquireResidentLease(asset)) {
            (void)manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
                ObjectRegistry& registry = manager->Registry();
                auto borrowed =
                    registry.Resolve<RenderTargetTexture2D>(registry.OwnerAccess(), object);
                auto texture = borrowed ? borrowed.Value().Get()
                                        : Result<RenderTargetTexture2D*>::Failure(borrowed.Error());
                if (texture) {
                    hold.authoredWidth = texture.Value()->sizeX;
                    hold.authoredHeight = texture.Value()->sizeY;
                }
            });
        }
    }

    const uint64 value = KeepHold(targets_, hold, ScriptHostValueKind::RenderTarget, why);
    if (value == 0) {
        (void)scene->RenderTargets().Release(asset);
    }

    return value;
}

uint64 ScriptRenderingBridge::CreateMaterial(AssetId parent, StringBuilderBase& why) noexcept {
    RenderMaterialScene* const materials = Materials();
    if (materials == nullptr) {
        why.Append("the script session is not bound to a World with a render scene");
        return 0;
    }

    auto created = materials->CreateRuntimeMaterial(parent);
    if (!created) {
        why.AppendFormat("the material could not be created ({})", ErrorCodeName(created.Error()));
        return 0;
    }

    const uint64 value =
        KeepHold(materials_, created.Value(), ScriptHostValueKind::DynamicMaterial, why);
    if (value == 0) {
        materials->ReleaseRuntimeMaterial(created.Value());
    }

    return value;
}

sparks::VmFaultKind ScriptRenderingBridge::CallCollection(Function function,
                                                          sparks::VmHostCall& call) noexcept {
    const bool sets =
        function == Function::SetCollectionScalar || function == Function::SetCollectionVector;
    const bool gets =
        function == Function::GetCollectionScalar || function == Function::GetCollectionVector;
    const bool vector =
        function == Function::SetCollectionVector || function == Function::GetCollectionVector;
    const usize valueScalars = vector ? ColorScalars : 1;
    const usize scalars = gets   ? OptionalTagScalars + valueScalars
                          : sets ? valueScalars
                          : function == Function::IsCollectionReady ? 1
                                                                    : 0;
    if (call.Refs().Size() <= ArgumentRef || call.Scalars().Size() < scalars ||
        ((sets || gets) && call.Buffers().IsEmpty())) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    AssetId collection;
    if (!AssetArgument(function, call.Refs()[ArgumentRef], collection)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 결과는 null이나 거짓으로 시작한다. `Set`의 Scalar는 인자라 건드리지 않는다.
    if (!sets) {
        for (usize at = 0; at < scalars; ++at) {
            call.Scalars()[at] = 0;
        }
    }

    World* const world = session_->BoundWorld();
    if (world == nullptr) {
        return sparks::VmFaultKind::None; // World가 끝났다
    }

    StringBuilder<FailureReasonBytes> why(detail::ScriptRenderingAllocator());
    auto* const values = world->GetSubsystem<ParameterCollectionSubsystem>();
    if (values == nullptr) {
        Fail(function, "the World holds no parameter collection values");
        return sparks::VmFaultKind::None;
    }

    if (function == Function::ResetCollection) {
        if (auto reset = values->ResetValues(collection); !reset) {
            why.AppendFormat("the collection could not be reset ({})",
                             ErrorCodeName(reset.Error()));
        }
    } else if (!sets && values->State(collection) == ParameterCollectionState::Unused) {
        // 처음 읽는 컬렉션이다. 실패한 것은 프레임마다 다시 읽지 않는다.
        if (auto used = values->Use(collection); !used) {
            why.AppendFormat("the collection could not be read ({})", ErrorCodeName(used.Error()));
        }
    }

    if (function == Function::IsCollectionReady) {
        call.Scalars()[0] = values->State(collection) == ParameterCollectionState::Ready ? 1 : 0;
    } else if ((sets || gets) && why.IsEmpty()) {
        // 읽기 전에는 파라미터 이름이 풀에 없을 수 있으므로 이름을 만든다.
        const StringView parameter = sparks::VmStringOf(call.Buffers()[0]);
        NamePool* const names = world->Objects().Names();
        auto name = names != nullptr ? names->TryIntern(parameter)
                                     : Result<Name>::Failure(ErrorCode::NotReady);
        ErrorCode error = name ? ErrorCode::None : name.Error();
        if (name && gets) {
            error = ReadCollectionValue(*values, collection, name.Value(), vector, call.Scalars());
        } else if (name) {
            auto set = vector ? values->SetVector(collection, name.Value(), ColorAt(call.Scalars()))
                              : values->SetScalar(collection, name.Value(),
                                                  static_cast<float>(NumberAt(call.Scalars(), 0)));
            error = set ? ErrorCode::None : set.Error();
        }

        // 읽는 중에 물으면 null이 맞는 답이다.
        const bool waits = gets && values->State(collection) == ParameterCollectionState::Loading;
        if (error != ErrorCode::None &&
            values->State(collection) == ParameterCollectionState::Failed) {
            // 읽지 못한 컬렉션의 오류는 에셋의 것이다. 파라미터 탓으로 적지 않는다.
            why.AppendFormat("the collection could not be read ({})", ErrorCodeName(error));
        } else if (error != ErrorCode::None && !waits) {
            DescribeCollectionError(error, parameter, why);
        }
    }

    if (!why.IsEmpty()) {
        Fail(function, why.View());
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptRenderingBridge::CallTarget(Function function,
                                                      sparks::VmHostCall& call) noexcept {
    const usize scalars = function == Function::Resize  ? 2
                          : function == Function::Clear ? ColorScalars
                          : function == Function::Draw  ? 0
                                                        : 1;
    if (call.Scalars().Size() < scalars ||
        (function == Function::Draw && call.Refs().Size() <= ArgumentRef)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const TargetHold* hold = nullptr;
    const RuntimeMaterialId* material = nullptr;
    if (!TargetArgument(function, call.Refs()[ReceiverRef], hold) ||
        (function == Function::Draw &&
         !MaterialArgument(function, call.Refs()[ArgumentRef], material))) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 놓은 값이나 World가 끝난 값은 할 일이 없다(크기는 0이다).
    RenderSceneSubsystem* const scene = hold != nullptr ? Scene() : nullptr;
    if (function == Function::Width || function == Function::Height) {
        const bool width = function == Function::Width;
        uint32 size = 0;
        if (scene != nullptr) {
            const auto shape = scene->RenderTargets().FindShape(hold->target);
            size = shape                      ? (width ? shape.Value().sizeX : shape.Value().sizeY)
                   : hold->target.IsRuntime() ? 0
                   : width                    ? hold->authoredWidth
                                              : hold->authoredHeight;
        }

        call.Scalars()[0] = size;
        return sparks::VmFaultKind::None;
    }

    if (function == Function::IsReady) {
        // 모양을 알면 Resize도 된다. 실행 중에 만든 것은 늘 안다.
        const bool ready = scene != nullptr && scene->RenderTargets().FindShape(hold->target);
        call.Scalars()[0] = ready ? 1 : 0;
        return sparks::VmFaultKind::None;
    }

    if (scene == nullptr) {
        return sparks::VmFaultKind::None;
    }

    StringBuilder<FailureReasonBytes> why(detail::ScriptRenderingAllocator());
    RenderTargetScene& targets = scene->RenderTargets();
    // 렌더 연결이 없으면 GPU 쪽 일은 하지 않는다. 전용 서버에서 정상인 상태라 알리지 않는다.
    const bool connected = scene->Connection() != nullptr;
    if (function == Function::Resize) {
        RenderTargetShape size;
        if (ReadTargetSize(call.Scalars(), size, why) && (connected || hold->target.IsRuntime())) {
            auto shape = targets.FindShape(hold->target);
            auto resized = shape ? Result<void>::Success() : Result<void>::Failure(shape.Error());
            if (shape) {
                RenderTargetShape next = shape.Value();
                next.sizeX = size.sizeX;
                next.sizeY = size.sizeY;
                resized = targets.Reshape(hold->target, next);
                if (!resized) {
                    // 장치가 못 만드는 크기도 모양으로 남는다. 하지 못했다고 알리므로 되돌린다.
                    (void)targets.Reshape(hold->target, shape.Value());
                }
            }

            if (!resized) {
                why.AppendFormat("the render target could not be resized ({})",
                                 ErrorCodeName(resized.Error()));
            }
        }
    } else if (function == Function::Clear) {
        if (connected) {
            auto cleared = targets.Clear(hold->target, ColorAt(call.Scalars()));
            if (cleared) {
                // 대상을 읽는 중이면 지우기가 줄에 서서 쓰기도 스스로 끝낸다.
                auto finished = targets.FinishWrite(hold->target);
                if (!finished && finished.Error() != ErrorCode::NotReady) {
                    cleared = Move(finished);
                }
            }

            if (!cleared) {
                why.AppendFormat("the render target could not be cleared ({})",
                                 ErrorCodeName(cleared.Error()));
            }
        }
    } else if (material == nullptr) {
        why.Append("the material is null");
    } else if (connected) {
        if (auto drawn = targets.DrawMaterial(hold->target, *material); !drawn) {
            why.AppendFormat("the material could not be drawn ({})", ErrorCodeName(drawn.Error()));
        }
    }

    if (!why.IsEmpty()) {
        Fail(function, why.View());
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptRenderingBridge::CallMaterial(Function function,
                                                        sparks::VmHostCall& call) noexcept {
    const bool usesRef = function == Function::SetTexture || function == Function::SetRenderTarget;
    const usize scalars = function == Function::SetScalar   ? 1
                          : function == Function::SetVector ? ColorScalars
                                                            : 0;
    if (call.Buffers().IsEmpty() || call.Scalars().Size() < scalars ||
        (usesRef && call.Refs().Size() <= ArgumentRef)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const RuntimeMaterialId* material = nullptr;
    const TargetHold* target = nullptr;
    AssetId texture;
    if (!MaterialArgument(function, call.Refs()[ReceiverRef], material) ||
        (function == Function::SetTexture &&
         !AssetArgument(function, call.Refs()[ArgumentRef], texture)) ||
        (function == Function::SetRenderTarget &&
         !TargetArgument(function, call.Refs()[ArgumentRef], target))) {
        return sparks::VmFaultKind::ContractViolation;
    }

    RenderMaterialScene* const materials = material != nullptr ? Materials() : nullptr;
    if (materials == nullptr) {
        return sparks::VmFaultKind::None; // 놓은 값이거나 World가 끝났다
    }

    if (function == Function::SetRenderTarget && target == nullptr) {
        Fail(function, "the render target is null");
        return sparks::VmFaultKind::None;
    }

    // 머티리얼이 아직 준비되지 않았으면 그 파라미터의 이름도 풀에 없을 수 있다. 그래서 찾기만 하지
    // 않고 이름을 만든다.
    const StringView parameter = sparks::VmStringOf(call.Buffers()[0]);
    NamePool* const names = session_->BoundWorld()->Objects().Names();
    auto name =
        names != nullptr ? names->TryIntern(parameter) : Result<Name>::Failure(ErrorCode::NotReady);
    auto set = name ? Result<void>::Success() : Result<void>::Failure(name.Error());
    if (name) {
        switch (function) {
        case Function::SetScalar:
            set = materials->SetScalar(*material, name.Value(),
                                       static_cast<float>(NumberAt(call.Scalars(), 0)));
            break;
        case Function::SetVector:
            set = materials->SetVector(*material, name.Value(), ColorAt(call.Scalars()));
            break;
        case Function::SetTexture:
            set = materials->SetTexture(*material, name.Value(), texture);
            break;
        default:
            set = target->target.IsRuntime()
                      ? materials->SetRenderTarget(*material, name.Value(), target->target.runtime)
                      : materials->SetTexture(*material, name.Value(), target->target.asset);
            break;
        }
    }

    if (!set) {
        StringBuilder<FailureReasonBytes> why(detail::ScriptRenderingAllocator());
        if (set.Error() == ErrorCode::NotFound) {
            why.AppendFormat("the material has no parameter '{}'", parameter);
        } else if (set.Error() == ErrorCode::TypeMismatch) {
            why.AppendFormat("the material parameter '{}' has another type", parameter);
        } else {
            why.AppendFormat("the material parameter '{}' could not be set ({})", parameter,
                             ErrorCodeName(set.Error()));
        }

        Fail(function, why.View());
    }

    return sparks::VmFaultKind::None;
}

bool ScriptRenderingBridge::AssetArgument(Function function, uint64 value, AssetId& out) noexcept {
    out = assets_->AssetOf(value);
    if (!out.IsNull()) {
        return true;
    }

    // `?` 없는 매개변수라 null은 컴파일러가 막는다.
    Log::Error(LogScriptRendering,
               "Sparks '{Function}' received an asset value ({Value}) the script asset bridge does "
               "not hold; the call faults",
               InfoOf(function).name, value);
    return false;
}

Result<RenderTargetRef> ScriptRenderingBridge::TargetOf(uint64 value) const noexcept {
    using Out = Result<RenderTargetRef>;
    if (value != 0 && ScriptHostValueKindOf(value) != ScriptHostValueKind::RenderTarget) {
        return Out::Failure(ErrorCode::TypeMismatch);
    }

    const TargetHold* const hold =
        value != 0 ? targets_.Find(HoldOfIndex(ScriptHostValueIndexOf(value))) : nullptr;
    return Out::Success(hold != nullptr ? hold->target : RenderTargetRef());
}

Result<RuntimeMaterialId> ScriptRenderingBridge::MaterialOf(uint64 value) const noexcept {
    using Out = Result<RuntimeMaterialId>;
    if (value != 0 && ScriptHostValueKindOf(value) != ScriptHostValueKind::DynamicMaterial) {
        return Out::Failure(ErrorCode::TypeMismatch);
    }

    const RuntimeMaterialId* const material =
        value != 0 ? materials_.Find(HoldOfIndex(ScriptHostValueIndexOf(value))) : nullptr;
    return Out::Success(material != nullptr ? *material : RuntimeMaterialId());
}

bool ScriptRenderingBridge::TargetArgument(Function function, uint64 value,
                                           const TargetHold*& out) noexcept {
    if (value != 0 && ScriptHostValueKindOf(value) != ScriptHostValueKind::RenderTarget) {
        Log::Error(LogScriptRendering,
                   "Sparks '{Function}' received a value ({Value}) that is not a render target; "
                   "the call faults",
                   InfoOf(function).name, value);
        return false;
    }

    out = value != 0 ? targets_.Find(HoldOfIndex(ScriptHostValueIndexOf(value))) : nullptr;
    return true;
}

bool ScriptRenderingBridge::MaterialArgument(Function function, uint64 value,
                                             const RuntimeMaterialId*& out) noexcept {
    if (value != 0 && ScriptHostValueKindOf(value) != ScriptHostValueKind::DynamicMaterial) {
        Log::Error(LogScriptRendering,
                   "Sparks '{Function}' received a value ({Value}) that is not a dynamic material; "
                   "the call faults",
                   InfoOf(function).name, value);
        return false;
    }

    out = value != 0 ? materials_.Find(HoldOfIndex(ScriptHostValueIndexOf(value))) : nullptr;
    return true;
}

RenderSceneSubsystem* ScriptRenderingBridge::Scene() const noexcept {
    World* const world = session_ != nullptr ? session_->BoundWorld() : nullptr;
    return world != nullptr ? world->GetSubsystem<RenderSceneSubsystem>() : nullptr;
}

RenderMaterialScene* ScriptRenderingBridge::Materials() const noexcept {
    const World* const world = session_ != nullptr ? session_->BoundWorld() : nullptr;
    return world != nullptr ? world->GetRenderMaterialScene() : nullptr;
}

void ScriptRenderingBridge::Fail(Function function, StringView why) noexcept {
    Log::Warning(LogScriptRendering, "Sparks '{Function}' did nothing: {Reason}",
                 InfoOf(function).name, why);
    ++failures_;
}

bool ScriptRenderingBridge::IsTargetAlive(void* context, uint64 index) noexcept {
    return static_cast<ScriptRenderingBridge*>(context)->targets_.IsValid(HoldOfIndex(index));
}

void ScriptRenderingBridge::ReleaseTarget(void* context, uint64 index) noexcept {
    ScriptRenderingBridge& bridge = *static_cast<ScriptRenderingBridge*>(context);
    auto taken = bridge.targets_.TryTake(HoldOfIndex(index));
    // 이미 놓은 번호이거나, World가 먼저 끝나 render target도 함께 끝났으면 할 일이 없다.
    RenderSceneSubsystem* const scene = taken ? bridge.Scene() : nullptr;
    if (scene != nullptr) {
        (void)scene->RenderTargets().Release(taken.Value().target);
    }
}

bool ScriptRenderingBridge::IsMaterialAlive(void* context, uint64 index) noexcept {
    return static_cast<ScriptRenderingBridge*>(context)->materials_.IsValid(HoldOfIndex(index));
}

void ScriptRenderingBridge::ReleaseMaterial(void* context, uint64 index) noexcept {
    ScriptRenderingBridge& bridge = *static_cast<ScriptRenderingBridge*>(context);
    auto taken = bridge.materials_.TryTake(HoldOfIndex(index));
    RenderMaterialScene* const materials = taken ? bridge.Materials() : nullptr;
    if (materials != nullptr) {
        materials->ReleaseRuntimeMaterial(taken.Value());
    }
}

} // namespace rocks
