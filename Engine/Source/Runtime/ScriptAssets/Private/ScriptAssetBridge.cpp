#include <ScriptAssets/ScriptAssetBridge.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include "ScriptAssetsAllocator.h"
#include "ScriptAssetsLog.h"

// Sparks 에셋 bridge 구현이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 a1-D3·a1-D7).
namespace rocks {

namespace {

constexpr StringView SoftLoadName = "Soft.Load";
// `Soft.Load<T>`의 서술자다(수신자 `Soft<T>` Scalar 2 — AssetLo·AssetHi, 결과 요청 handle Ref 1).
constexpr StringView SoftLoadDescriptor = "zs2>x";
constexpr StringView LoadAllName = "Assets.LoadAll";
// `Assets.LoadAll<T>`의 서술자다(인자 `Array<Soft<T>>` Buf 1 — 원소 Scalar 2, 결과 요청 handle
// Ref 1).
constexpr StringView LoadAllDescriptor = "A<zs2>>x";
constexpr StringView ProgressName = "LoadRequest.Progress";
// `LoadRequest.Progress`의 서술자다(수신자 요청 handle Ref 1, 결과 float Scalar 1).
constexpr StringView ProgressDescriptor = "x>f64";
// `Assets.Find<T>(path)` — 경로 string, 결과 `Soft<T>?`(Scalar [있음, AssetLo, AssetHi] — 29.14절).
constexpr StringView FindName = "Assets.Find";
constexpr StringView FindDescriptor = "s>?<zs2>";
constexpr uint32 OptionalSoftSlots = 3;
// `Asset("…")` Soft 리터럴의 공급자 종류다(결과 타입 이름 `Soft<T>`의 머리 — 29.16절 a3c2-D3).
constexpr StringView SoftLiteralKind = "Soft";
// `Soft<T>` 값의 Scalar slot 수다(AssetLo·AssetHi).
constexpr uint32 SoftValueSlots = 2;
constexpr StringView NoAssetManagerReason = "no asset manager is given to the script asset bridge";
// 세대 폭(ScriptAssetGenerationMask)의 bit 수다 — 번호 = 세대 << 칸 bit | 칸.
constexpr uint32 ScriptAssetGenerationBits = 24;

constexpr uint64 EncodeScriptAssetIndex(uint32 generation, uint32 slot) noexcept {
    return (uint64(generation) << ScriptAssetSlotBits) | slot;
}

constexpr uint32 ScriptAssetSlotOf(uint64 index) noexcept {
    return static_cast<uint32>(index & (ScriptAssetSlotLimit - 1));
}

constexpr uint32 ScriptAssetGenerationOf(uint64 index) noexcept {
    return static_cast<uint32>((index >> ScriptAssetSlotBits) & ScriptAssetGenerationMask);
}

// 번호가 칸·세대 bit 밖을 쓰는지다(그런 번호는 어느 칸도 아니다).
constexpr bool HasScriptAssetExtraBits(uint64 index) noexcept {
    return (index >> (ScriptAssetSlotBits + ScriptAssetGenerationBits)) != 0;
}

// 다음 세대다(0을 건너뛴다 — 0 세대 번호는 없다).
uint32 NextScriptAssetGeneration(uint32 generation) noexcept {
    const uint32 next = (generation + 1) & ScriptAssetGenerationMask;
    return next == 0 ? 1 : next;
}

// 빈 칸을 하나 얻는다(비운 칸 먼저). 새 칸을 만들 때 비운 칸 표 자리도 미리 잡는다(놓기가 실패하지
// 않게). 칸 수 상한은 할당 실패와 같다(OutOfMemory).
template <typename Slot>
Result<uint32> AcquireScriptAssetSlot(Array<Slot>& slots, Array<uint32>& free) noexcept {
    if (!free.IsEmpty()) {
        auto popped = free.TryPopBack();
        if (popped) {
            return Result<uint32>::Success(popped.Value());
        }
    }

    if (slots.Size() >= ScriptAssetSlotLimit) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto reserved = free.TryEnsureCapacity(slots.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto added = slots.TryEmplaceBack(); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(slots.Size() - 1));
}

// 참조 이름의 타입 인자 앞 부분이다(`Soft.Load<ScriptPack>` → `Soft.Load`).
StringView ScriptAssetNameHead(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == '<') {
            return StringView(name.Data(), at);
        }
    }

    return name;
}

// 엔진 로드 오류의 VM 결과 코드다(SL 7.4절 — 없는 에셋은 NotFound, 그 밖은 LoadFailed).
uint64 ScriptLoadErrorCode(ErrorCode error) noexcept {
    return sparks::VmErrorResultCode(error == ErrorCode::NotFound
                                         ? sparks::VmScriptError::NotFound
                                         : sparks::VmScriptError::LoadFailed);
}

} // namespace

uint64 ScriptAssetBridge::AssetIdHash::operator()(const AssetId& id) const noexcept {
    return Hash<Guid>{}(id.value);
}

ScriptAssetBridge::RequestSlot::RequestSlot() noexcept : elements(detail::ScriptAssetsAllocator()) {
}

ScriptAssetBridge::ScriptAssetBridge(AssetManager* assets,
                                     const ScriptAssetLookup* editing) noexcept
    : assets_(assets), editing_(editing), assetSlots_(detail::ScriptAssetsAllocator()),
      freeAssets_(detail::ScriptAssetsAllocator()), assetIndex_(detail::ScriptAssetsAllocator()),
      requestSlots_(detail::ScriptAssetsAllocator()),
      freeRequests_(detail::ScriptAssetsAllocator()), loadTypes_(detail::ScriptAssetsAllocator()),
      loadIds_(detail::ScriptAssetsAllocator()), elementValues_(detail::ScriptAssetsAllocator()),
      flights_(detail::ScriptAssetsAllocator()), queue_(detail::ScriptAssetsAllocator()),
      literalAssets_(detail::ScriptAssetsAllocator()) {
}

ScriptAssetBridge::~ScriptAssetBridge() {
    // 남은 로드 callback(취소 통지 포함)은 다음 Pump에서 끊긴 길을 보고 아무것도 하지 않는다.
    if (link_) {
        link_->bridge = nullptr;
    }

    ReleaseAll();
}

ScriptSessionExtension ScriptAssetBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptAssetBridge::Install};
}

AssetId ScriptAssetBridge::AssetOf(uint64 value) const noexcept {
    if (ScriptHostValueKindOf(value) != ScriptHostValueKind::Asset) {
        return AssetId{};
    }

    const AssetSlot* slot = FindAsset(ScriptHostValueIndexOf(value));
    return slot != nullptr ? slot->id : AssetId{};
}

const AssetLease* ScriptAssetBridge::LeaseOf(uint64 value) noexcept {
    if (ScriptHostValueKindOf(value) != ScriptHostValueKind::Asset) {
        return nullptr;
    }

    AssetSlot* slot = FindAsset(ScriptHostValueIndexOf(value));
    return slot != nullptr && ResolveAsset(*slot) ? &slot->lease : nullptr;
}

Result<void> ScriptAssetBridge::Collect() noexcept {
    if (runtime_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (AssetSlot& slot : assetSlots_) {
        slot.marked = false;
        slot.pinned = false;
    }

    auto visited = runtime_->Session().VisitRefValues(
        [](void* context, uint64 value) noexcept {
            ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
            if (ScriptHostValueKindOf(value) != ScriptHostValueKind::Asset) {
                return;
            }

            if (AssetSlot* slot = bridge.FindAsset(ScriptHostValueIndexOf(value))) {
                slot->marked = true;
            }
        },
        this);
    if (!visited) {
        return visited;
    }

    // 캡처한 클래스 초기값이 가리키는 칸(하드 리터럴 — 29.32절 c4-D6)은 칸을 남긴다.
    auto pinned = runtime_->VisitCapturedRefValues(
        [](void* context, uint64 value) noexcept {
            ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
            if (ScriptHostValueKindOf(value) != ScriptHostValueKind::Asset) {
                return;
            }

            if (AssetSlot* slot = bridge.FindAsset(ScriptHostValueIndexOf(value))) {
                slot->pinned = true;
            }
        },
        this);
    if (!pinned) {
        return pinned;
    }

    // 아직 꺼내지 않은(또는 꺼낸) 요청 결과도 쥔 값이다 — 요청 handle이 살아 있는 동안 유지한다.
    // 진행 중인 `LoadAll`의 끝난 원소도 결과 배열에 들어갈 값이다(a3a-D4).
    for (const RequestSlot& request : requestSlots_) {
        if (!request.used) {
            continue;
        }

        for (const RequestElement& element : request.elements) {
            if (element.value == 0) {
                continue;
            }

            if (AssetSlot* slot = FindAsset(ScriptHostValueIndexOf(element.value))) {
                slot->marked = true;
            }
        }
    }

    for (uint32 index = 0; index < assetSlots_.Size(); ++index) {
        AssetSlot& slot = assetSlots_[index];
        if (!slot.used || slot.marked) {
            continue;
        }

        // 캡처만 가리키면 미해석으로 돌린다(instance 없이 상주를 붙잡지 않는다).
        if (slot.pinned) {
            slot.lease = AssetLease{};
            continue;
        }

        FreeAsset(index);
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetBridge::Install(void* context, ScriptSession& session,
                                        ScriptRuntime& runtime,
                                        StringBuilderBase& reason) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        Log::Error(LogScriptAssets,
                   "Script asset bridge refused a second script session (one bridge serves one "
                   "session)");
        reason.Append("the script asset bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!bridge.link_) {
        auto made = SharedPtr<Link>::TryMake(detail::ScriptAssetsAllocator(), Link{&bridge});
        if (!made) {
            reason.Append("the script asset bridge could not allocate its load callback link");
            return Result<void>::Failure(made.Error());
        }

        bridge.link_ = Move(made.Value());
    }

    bridge.types_ = &runtime.Host().Registry().Types();

    ScriptHostValueOps assetOps;
    assetOps.claimsType = &ScriptAssetBridge::ClaimsAssetType;
    assetOps.toId = &ScriptAssetBridge::AssetIdOf;
    assetOps.fromId = &ScriptAssetBridge::AssetOfId;
    if (auto registered = runtime.RegisterHostValueKind(
            ScriptHostValueKind::Asset, &ScriptAssetBridge::IsLiveAsset, &bridge, assetOps);
        !registered) {
        reason.AppendFormat("the asset host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    ScriptHostValueOps requestOps;
    requestOps.release = &ScriptAssetBridge::ReleaseRequest;
    requestOps.watchLoad = &ScriptAssetBridge::WatchRequest;
    if (auto registered =
            runtime.RegisterHostValueKind(ScriptHostValueKind::LoadRequest,
                                          &ScriptAssetBridge::IsLiveRequest, &bridge, requestOps);
        !registered) {
        reason.AppendFormat("the load request host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    const ScriptLanguageFunction functions[] = {
        {SoftLoadName, &bridge, &ScriptAssetBridge::BindLoad, &ScriptAssetBridge::CallLoad},
        {LoadAllName, &bridge, &ScriptAssetBridge::BindLoadAll, &ScriptAssetBridge::CallLoadAll},
        {ProgressName, &bridge, &ScriptAssetBridge::BindProgress, &ScriptAssetBridge::CallProgress},
        {FindName, &bridge, &ScriptAssetBridge::BindFind, &ScriptAssetBridge::CallFind}};
    for (const ScriptLanguageFunction& function : functions) {
        if (auto registered = runtime.RegisterLanguageFunction(function); !registered) {
            reason.AppendFormat("the host function '{}' could not be registered ({})",
                                function.name, ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    const ScriptLiteralProvider literals[] = {
        {SoftLiteralKind, &bridge, &ScriptAssetBridge::BindSoftLiteral,
         &ScriptAssetBridge::MakeSoftLiteral},
        {ScriptHardAssetLiteralKind, &bridge, &ScriptAssetBridge::BindHardLiteral,
         &ScriptAssetBridge::MakeHardLiteral}};
    for (const ScriptLiteralProvider& literal : literals) {
        if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
            reason.AppendFormat("the '{}' literal provider could not be registered ({})",
                                literal.kind, ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    const ScriptRuntimeListener listener{&bridge, &ScriptAssetBridge::OnFrameEnd,
                                         &ScriptAssetBridge::OnClosed};
    if (auto added = runtime.AddListener(listener); !added) {
        reason.AppendFormat("the script asset bridge could not listen to the runtime ({})",
                            ErrorCodeName(added.Error()));
        return added;
    }

    bridge.session_ = &session;
    bridge.runtime_ = &runtime;
    bridge.framesSinceCollect_ = 0;
    return Result<void>::Success();
}

bool ScriptAssetBridge::IsLiveAsset(void* context, uint64 index) noexcept {
    return static_cast<const ScriptAssetBridge*>(context)->FindAsset(index) != nullptr;
}

bool ScriptAssetBridge::AssetIdOf(void* context, uint64 index, Guid& out) noexcept {
    const AssetSlot* slot = static_cast<const ScriptAssetBridge*>(context)->FindAsset(index);
    if (slot == nullptr) {
        return false;
    }

    out = slot->id.value;
    return true;
}

bool ScriptAssetBridge::AssetOfId(void* context, const Guid& id, TypeId target,
                                  uint64& index) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    const AssetId asset{id};
    if (bridge.editing_ != nullptr) {
        return bridge.EditAssetOfId(asset, target, index);
    }

    if (bridge.assets_ == nullptr) {
        Log::Warning(LogScriptAssets,
                     "Engine write of asset {Asset} to a Sparks asset value was refused: {Reason}",
                     asset.value, NoAssetManagerReason);
        return false;
    }

    // 이미 에셋 표에 있으면 그 칸이다(같은 에셋은 같은 값 — a1-D3, 칸 키는 원본 id — c6-D1).
    // 미해석 칸(하드 리터럴)은 아래 상주 확인을 거쳐 그 칸에 lease를 넣는다(29.32절 c4-D4).
    auto source = bridge.assets_->SourceAssetOf(asset);
    if (const uint32* existing = source ? bridge.assetIndex_.Find(source.Value()) : nullptr;
        existing != nullptr && bridge.assetSlots_[*existing].lease.IsValid()) {
        const AssetSlot& slot = bridge.assetSlots_[*existing];
        if (!bridge.IsAssetOf(slot.lease, target)) {
            Log::Warning(LogScriptAssets,
                         "Engine write of asset {Asset} to a Sparks asset value was refused: the "
                         "asset is not of the value's type",
                         asset.value);
            return false;
        }

        index = EncodeScriptAssetIndex(slot.generation, *existing);
        return true;
    }

    // 엔진 쓰기는 동기다 — 로드를 시작하지 않고 상주 에셋만 받는다(a2-D4).
    auto lease = bridge.assets_->AcquireResidentLease(asset);
    if (!lease) {
        const ErrorCode error = lease.Error();
        Log::Warning(LogScriptAssets,
                     "Engine write of asset {Asset} to a Sparks asset value was refused: {Reason} "
                     "({Error})",
                     asset.value,
                     StringView(error == ErrorCode::NotReady
                                    ? "the asset is not resident; load it first (Soft<T>.Load) "
                                      "or hold it as a hard dependency"
                                : error == ErrorCode::NotFound
                                    ? "the asset is not in the cooked manifest"
                                    : "the asset could not be held"),
                     ErrorCodeName(error));
        return false;
    }

    if (!bridge.IsAssetOf(lease.Value(), target)) {
        Log::Warning(LogScriptAssets,
                     "Engine write of asset {Asset} to a Sparks asset value was refused: the "
                     "asset is not of the value's type",
                     asset.value);
        return false;
    }

    auto adopted = bridge.AdoptAsset(Move(lease.Value()));
    if (!adopted) {
        Log::Warning(LogScriptAssets,
                     "Engine write of asset {Asset} to a Sparks asset value was refused: the "
                     "asset table could not take it ({Error})",
                     asset.value, ErrorCodeName(adopted.Error()));
        return false;
    }

    index = adopted.Value();
    return true;
}

bool ScriptAssetBridge::EditAssetOfId(AssetId asset, TypeId target, uint64& index) noexcept {
    // 저작 데이터는 AssetManager를 거치지 않고 읽히므로 상주를 요구하면 레벨을 열 수 없다(51장
    // ea-D3). 칸은 하드 리터럴과 같은 미해석 칸이다(29.32절 c4-D3).
    auto type = TypeOfAsset(asset);
    if (type) {
        if (target != TypeId{} && !IsTypeOf(type.Value(), target)) {
            Log::Warning(LogScriptAssets,
                         "Edit of a Sparks asset value to asset {Asset} was refused: the asset is "
                         "not of the value's type",
                         asset.value);
            return false;
        }
    } else if (type.Error() == ErrorCode::NotFound || type.Error() == ErrorCode::AlreadyExists) {
        // 지워졌거나 같은 id가 둘이다. 거부하면 담은 객체를 읽지 못하고, 비우면 저장할 때 참조를
        // 잃는다.
        Log::Warning(LogScriptAssets,
                     "A Sparks asset value refers to asset {Asset}, which the project does not "
                     "have as one asset ({Error}); the reference is kept",
                     asset.value, ErrorCodeName(type.Error()));
    } else {
        Log::Warning(LogScriptAssets,
                     "Edit of a Sparks asset value to asset {Asset} was refused: its type could "
                     "not be looked up ({Error})",
                     asset.value, ErrorCodeName(type.Error()));
        return false;
    }

    auto slot = SlotFor(asset);
    if (!slot) {
        Log::Warning(LogScriptAssets,
                     "Edit of a Sparks asset value to asset {Asset} was refused: the asset table "
                     "could not take it ({Error})",
                     asset.value, ErrorCodeName(slot.Error()));
        return false;
    }

    index = EncodeScriptAssetIndex(assetSlots_[slot.Value()].generation, slot.Value());
    return true;
}

bool ScriptAssetBridge::IsLiveRequest(void* context, uint64 index) noexcept {
    return static_cast<ScriptAssetBridge*>(context)->FindRequest(index) != nullptr;
}

bool ScriptAssetBridge::ClaimsAssetType(void* context, TypeId type) noexcept {
    return static_cast<const ScriptAssetBridge*>(context)->IsAssetType(type);
}

void ScriptAssetBridge::ReleaseRequest(void* context, uint64 index) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (bridge.FindRequest(index) != nullptr) {
        bridge.FreeRequest(ScriptAssetSlotOf(index));
    }
}

sparks::VmHost::LoadState ScriptAssetBridge::WatchRequest(void* context, uint64 index, bool take,
                                                          sparks::VmLoadOutcome& out) noexcept {
    RequestSlot* request = static_cast<ScriptAssetBridge*>(context)->FindRequest(index);
    if (request == nullptr) {
        return sparks::VmHost::LoadState::NotRequest;
    }

    if (!request->done) {
        return sparks::VmHost::LoadState::Pending;
    }

    if (take && request->taken) {
        return sparks::VmHost::LoadState::Taken;
    }

    request->taken = request->taken || take;
    out.value = request->value;
    out.buffer = request->buffer;
    out.error = request->error;
    return sparks::VmHost::LoadState::Ready;
}

Result<uint64> ScriptAssetBridge::BindLoad(void* context, StringView name, StringView descriptor,
                                           TypeId typeArgument,
                                           StringBuilderBase& reason) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (ScriptAssetNameHead(name) != SoftLoadName) {
        reason.Append("the script asset bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != SoftLoadDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            SoftLoadDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return bridge.BindLoadType(typeArgument, reason);
}

sparks::VmFaultKind ScriptAssetBridge::CallLoad(void* context, uint64 value,
                                                sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (value >= bridge.loadTypes_.Size() || call.Scalars().Size() < 2 || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const AssetId id{ScriptHost::AssetOfSlots(call.Scalars()[0], call.Scalars()[1])};
    auto started = bridge.StartRequest(Span<const AssetId>(&id, 1), bridge.loadTypes_[value], false,
                                       call.Viewer());
    if (!started) {
        call.Fail(started.Error());
        return sparks::VmFaultKind::None;
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::LoadRequest, started.Value());
    return sparks::VmFaultKind::None;
}

Result<uint64> ScriptAssetBridge::BindLoadAll(void* context, StringView name, StringView descriptor,
                                              TypeId typeArgument,
                                              StringBuilderBase& reason) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (ScriptAssetNameHead(name) != LoadAllName) {
        reason.Append("the script asset bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != LoadAllDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            LoadAllDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return bridge.BindLoadType(typeArgument, reason);
}

sparks::VmFaultKind ScriptAssetBridge::CallLoadAll(void* context, uint64 value,
                                                   sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (value >= bridge.loadTypes_.Size() || call.Buffers().Size() < 1 || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    // 목록은 `Soft<T>` 원소(Scalar 2)의 Array다 — null은 빈 목록이다. 원소 배치는 첫 원소를 넣을
    // 때 정해지므로(빈 `[]` 리터럴은 배치가 비었다) 원소가 있을 때만 본다.
    const sparks::VmBuffer* list = call.Buffers()[0];
    const uint32 count = list == nullptr ? 0 : list->count;
    if (list != nullptr &&
        (list->kind != sparks::VmBufferKind::Array ||
         (count != 0 && (list->valueBank != static_cast<uint8>(sparks::BytecodeBank::Scalar) ||
                         list->valueSlots != SoftValueSlots)))) {
        return sparks::VmFaultKind::ContractViolation;
    }

    bridge.loadIds_.Clear();
    if (auto reserved = bridge.loadIds_.TryEnsureCapacity(count); !reserved) {
        call.Fail(reserved.Error());
        return sparks::VmFaultKind::None;
    }

    const uint64* slots = count == 0 ? nullptr : reinterpret_cast<const uint64*>(list->Bytes());
    for (uint32 element = 0; element < count; ++element) {
        const uint64* soft = slots + uint64(element) * SoftValueSlots;
        static_cast<void>(
            bridge.loadIds_.TryPushBack(AssetId{ScriptHost::AssetOfSlots(soft[0], soft[1])}));
    }

    auto started =
        bridge.StartRequest(bridge.loadIds_.View(), bridge.loadTypes_[value], true, call.Viewer());
    if (!started) {
        call.Fail(started.Error());
        return sparks::VmFaultKind::None;
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::LoadRequest, started.Value());
    return sparks::VmFaultKind::None;
}

Result<uint64> ScriptAssetBridge::BindProgress(void*, StringView name, StringView descriptor,
                                               TypeId, StringBuilderBase& reason) noexcept {
    if (name != ProgressName) {
        reason.Append("the script asset bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != ProgressDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            ProgressDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint64>::Success(0);
}

sparks::VmFaultKind ScriptAssetBridge::CallProgress(void* context, uint64,
                                                    sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (call.Refs().Size() < 1 || call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const uint64 receiver = call.Refs()[0];
    const RequestSlot* request = ScriptHostValueKindOf(receiver) == ScriptHostValueKind::LoadRequest
                                     ? bridge.FindRequest(ScriptHostValueIndexOf(receiver))
                                     : nullptr;
    if (request == nullptr) {
        Log::Error(LogScriptAssets,
                   "LoadRequest.Progress got a receiver ({Value}) that is not a live load request",
                   receiver);
        return sparks::VmFaultKind::ContractViolation;
    }

    // 끝났거나(실패 포함) 원소가 없으면 1이다(a3a-D3 — IsDone과 같다).
    const usize count = request->elements.Size();
    const double progress = request->done || count == 0 ? 1.0
                                                        : static_cast<double>(request->finished) /
                                                              static_cast<double>(count);
    call.Scalars()[0] = platform::BitCast<uint64>(progress);
    return sparks::VmFaultKind::None;
}

Result<AssetId> ScriptAssetBridge::FindAssetByPath(StringView path) const noexcept {
    if (editing_ != nullptr) {
        return editing_->FindByPath(path);
    }

    return assets_ != nullptr ? assets_->FindByPath(path)
                              : Result<AssetId>::Failure(ErrorCode::WrongContext);
}

Result<TypeId> ScriptAssetBridge::TypeOfAsset(AssetId asset) const noexcept {
    if (editing_ != nullptr) {
        return editing_->AssetType(asset);
    }

    return assets_ != nullptr ? assets_->AssetType(asset)
                              : Result<TypeId>::Failure(ErrorCode::WrongContext);
}

Result<uint64> ScriptAssetBridge::BindLiteralAsset(const ScriptLiteralRequest& request,
                                                   StringBuilderBase& reason) noexcept {
    using Out = Result<uint64>;
    if (assets_ == nullptr && editing_ == nullptr) {
        reason.Append(NoAssetManagerReason);
        return Out::Failure(ErrorCode::WrongContext);
    }

    if (!request.namedArguments.IsEmpty()) {
        reason.Append("an asset literal takes no named arguments");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsAssetType(request.target)) {
        reason.Append("the asset literal's target type is not a registered asset class");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 경로 조회와 타입 검사는 `Assets.Find`와 같다 — 다른 것은 결과가 null이 아니라 링크 거부다.
    auto found = FindAssetByPath(request.text);
    if (!found) {
        reason.AppendFormat(found.Error() == ErrorCode::NotFound
                                ? "no asset has the path '{}'"
                            : found.Error() == ErrorCode::InvalidArgument
                                ? "the path '{}' breaks the asset path rules"
                                : "the path '{}' could not be looked up",
                            request.text);
        return Out::Failure(found.Error());
    }

    auto type = TypeOfAsset(found.Value());
    if (!type || !IsTypeOf(type.Value(), request.target)) {
        reason.AppendFormat("the asset at path '{}' is not of the literal's type", request.text);
        return Out::Failure(type ? ErrorCode::TypeMismatch : type.Error());
    }

    usize index = 0;
    while (index < literalAssets_.Size() && literalAssets_[index] != found.Value()) {
        ++index;
    }

    if (index == literalAssets_.Size()) {
        if (auto pushed = literalAssets_.TryPushBack(found.Value()); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(index);
}

Result<ScriptLiteralValue> ScriptAssetBridge::BindSoftLiteral(void* context,
                                                              const ScriptLiteralRequest& request,
                                                              StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    auto index = static_cast<ScriptAssetBridge*>(context)->BindLiteralAsset(request, reason);
    if (!index) {
        return Out::Failure(index.Error());
    }

    ScriptLiteralValue value;
    value.value = index.Value();
    value.bank = static_cast<uint8>(sparks::BytecodeBank::Scalar);
    value.slots = static_cast<uint8>(SoftValueSlots);
    return Out::Success(value);
}

Result<ScriptLiteralValue> ScriptAssetBridge::BindHardLiteral(void* context,
                                                              const ScriptLiteralRequest& request,
                                                              StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    auto index = static_cast<ScriptAssetBridge*>(context)->BindLiteralAsset(request, reason);
    if (!index) {
        return Out::Failure(index.Error());
    }

    // 에셋 값은 Ref 1 host 값이다(`T?`의 없음은 0 — 29.32절 c4-D2).
    ScriptLiteralValue value;
    value.value = index.Value();
    value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
    value.slots = 1;
    return Out::Success(value);
}

sparks::VmFaultKind ScriptAssetBridge::MakeHardLiteral(void* context, uint64 value,
                                                       sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (value >= bridge.literalAssets_.Size() || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // bind가 정한 번호다 — 계약 위반
    }

    // 같은 에셋은 같은 칸이다. 새 칸은 미해석이다(AssetManager를 부르지 않는다 — c4-D3).
    auto slot = bridge.SlotFor(bridge.literalAssets_[value]);
    if (!slot) {
        call.Fail(slot.Error());
        return sparks::VmFaultKind::None;
    }

    call.Refs()[0] = MakeScriptHostValue(
        ScriptHostValueKind::Asset,
        EncodeScriptAssetIndex(bridge.assetSlots_[slot.Value()].generation, slot.Value()));
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptAssetBridge::MakeSoftLiteral(void* context, uint64 value,
                                                       sparks::VmHostCall& call) noexcept {
    const ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (value >= bridge.literalAssets_.Size() || call.Scalars().Size() < SoftValueSlots) {
        return sparks::VmFaultKind::ContractViolation; // bind가 정한 번호다 — 계약 위반
    }

    ScriptHost::AssetSlots(bridge.literalAssets_[value].value, call.Scalars()[0],
                           call.Scalars()[1]);
    return sparks::VmFaultKind::None;
}

Result<uint64> ScriptAssetBridge::BindFind(void* context, StringView name, StringView descriptor,
                                           TypeId typeArgument,
                                           StringBuilderBase& reason) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (ScriptAssetNameHead(name) != FindName) {
        reason.Append("the script asset bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != FindDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            FindDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return bridge.BindLoadType(typeArgument, reason);
}

sparks::VmFaultKind ScriptAssetBridge::CallFind(void* context, uint64 value,
                                                sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (value >= bridge.loadTypes_.Size() || call.Buffers().Size() < 1 ||
        call.Scalars().Size() < OptionalSoftSlots) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    // 없음은 모든 slot 0이다(Soft 묶음 — EI2f5e).
    call.Scalars()[0] = 0;
    call.Scalars()[1] = 0;
    call.Scalars()[2] = 0;
    const StringView path = sparks::VmStringOf(call.Buffers()[0]);
    const TypeId expected = bridge.loadTypes_[value];
    auto found = bridge.FindAssetByPath(path);
    if (!found) {
        if (found.Error() == ErrorCode::NotFound) {
            Log::Debug(LogScriptAssets, "Assets.Find found no asset at path '{Path}'", path);
        } else if (found.Error() == ErrorCode::InvalidArgument) {
            Log::Warning(LogScriptAssets,
                         "Assets.Find got path '{Path}', which breaks the asset path rules; "
                         "the result is null",
                         path);
        } else {
            Log::Error(LogScriptAssets, "Assets.Find could not look up path '{Path}': {Error}",
                       path, ErrorCodeName(found.Error()));
        }

        return sparks::VmFaultKind::None;
    }

    auto type = bridge.TypeOfAsset(found.Value());
    if (!type) {
        Log::Error(LogScriptAssets,
                   "Assets.Find found asset {Asset} at path '{Path}' but could not read its "
                   "type: {Error}",
                   found.Value(), path, ErrorCodeName(type.Error()));
        return sparks::VmFaultKind::None;
    }

    if (!bridge.IsTypeOf(type.Value(), expected)) {
        Log::Debug(LogScriptAssets,
                   "Assets.Find found asset {Asset} at path '{Path}', but it is not of the "
                   "requested type; the result is null",
                   found.Value(), path);
        return sparks::VmFaultKind::None;
    }

    call.Scalars()[0] = 1;
    ScriptHost::AssetSlots(found.Value().value, call.Scalars()[1], call.Scalars()[2]);
    return sparks::VmFaultKind::None;
}

void ScriptAssetBridge::OnFrameEnd(void* context, ScriptRuntime&) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    // handle을 놓아 빈 자리는 여기서 찬다(release는 할당할 수 없다 — a3b-D1).
    bridge.AdmitQueued(0, true);
    if (++bridge.framesSinceCollect_ < ScriptAssetCollectInterval) {
        return;
    }

    bridge.framesSinceCollect_ = 0;
    if (auto collected = bridge.Collect(); !collected) {
        Log::Warning(LogScriptAssets,
                     "Script asset collection at frame end could not visit the session values: "
                     "{Error}; asset values stay resident until the next collection",
                     ErrorCodeName(collected.Error()));
    }
}

void ScriptAssetBridge::OnClosed(void* context, ScriptRuntime&) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    bridge.ReleaseAll();
    bridge.loadTypes_.Clear();
    bridge.literalAssets_.Clear();
    bridge.runtime_ = nullptr;
}

void ScriptAssetBridge::OnLoaded(const SharedPtr<Link>& link, uint32 slot, uint32 generation,
                                 uint32 element, Result<AssetLease>&& lease,
                                 const AssetDiagnostic& diagnostic) noexcept {
    ScriptAssetBridge* bridge = link ? link->bridge : nullptr;
    if (bridge == nullptr || slot >= bridge->requestSlots_.Size()) {
        return; // bridge가 먼저 소멸했다 — lease는 여기서 놓인다
    }

    const RequestSlot& request = bridge->requestSlots_[slot];
    if (!request.used || request.generation != generation || request.done ||
        element >= request.elements.Size() || request.elements[element].done) {
        return; // 놓인 요청(·실패로 끝난 요청의 남은 원소)의 취소 통지다
    }

    if (!bridge->FinishElement(slot, element, Move(lease), diagnostic)) {
        return;
    }

    // 끝난 요청을 알린 뒤 그 instance의 대기 요청을 낸다(진행 수가 줄었다 — a3b-D1).
    const uint64 viewer = bridge->requestSlots_[slot].viewer;
    bridge->NotifyDone(slot);
    bridge->AdmitQueued(viewer, false);
}

void ScriptAssetBridge::NotifyDone(uint32 slot) noexcept {
    if (runtime_ == nullptr) {
        return;
    }

    const RequestSlot& done = requestSlots_[slot];
    sparks::VmLoadOutcome outcome;
    outcome.value = done.value;
    outcome.buffer = done.buffer;
    outcome.error = done.error;
    runtime_->Session().CompleteLoad(
        MakeScriptHostValue(ScriptHostValueKind::LoadRequest,
                            EncodeScriptAssetIndex(done.generation, slot)),
        outcome);
}

ScriptAssetBridge::AssetSlot* ScriptAssetBridge::FindAsset(uint64 index) noexcept {
    return const_cast<AssetSlot*>(static_cast<const ScriptAssetBridge*>(this)->FindAsset(index));
}

const ScriptAssetBridge::AssetSlot* ScriptAssetBridge::FindAsset(uint64 index) const noexcept {
    const uint32 slot = ScriptAssetSlotOf(index);
    if (HasScriptAssetExtraBits(index) || slot >= assetSlots_.Size()) {
        return nullptr;
    }

    const AssetSlot& found = assetSlots_[slot];
    return found.used && found.generation == ScriptAssetGenerationOf(index) ? &found : nullptr;
}

ScriptAssetBridge::RequestSlot* ScriptAssetBridge::FindRequest(uint64 index) noexcept {
    const uint32 slot = ScriptAssetSlotOf(index);
    if (HasScriptAssetExtraBits(index) || slot >= requestSlots_.Size()) {
        return nullptr;
    }

    RequestSlot& found = requestSlots_[slot];
    return found.used && found.generation == ScriptAssetGenerationOf(index) ? &found : nullptr;
}

bool ScriptAssetBridge::IsAssetType(TypeId type) const noexcept {
    if (types_ == nullptr || type == TypeId{}) {
        return false;
    }

    auto lease = types_->Acquire(type);
    return lease && lease.Value().IsA(TypeIdOf<Asset>());
}

bool ScriptAssetBridge::IsTypeOf(TypeId type, TypeId target) const noexcept {
    if (types_ == nullptr || type == TypeId{}) {
        return false;
    }

    auto lease = types_->Acquire(type);
    return lease && lease.Value().IsA(target);
}

bool ScriptAssetBridge::IsAssetOf(const AssetLease& lease, TypeId target) const noexcept {
    if (target == TypeId{}) {
        return true;
    }

    bool matched = false;
    auto opened = assets_->With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets_->Registry();
        auto type = registry.AcquireType(registry.OwnerAccess(), object);
        matched = type && type.Value().IsA(target);
    });
    return opened && matched;
}

Result<uint64> ScriptAssetBridge::BindLoadType(TypeId typeArgument,
                                               StringBuilderBase& reason) noexcept {
    if (assets_ == nullptr && editing_ == nullptr) {
        reason.Append(NoAssetManagerReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    if (typeArgument == TypeId{} || !IsAssetType(typeArgument)) {
        reason.Append(
            "the load type argument is not a registered asset class (derived from Asset)");
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < loadTypes_.Size(); ++index) {
        if (loadTypes_[index] == typeArgument) {
            return Result<uint64>::Success(index);
        }
    }

    if (auto added = loadTypes_.TryPushBack(typeArgument); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(loadTypes_.Size() - 1);
}

Result<uint64> ScriptAssetBridge::StartRequest(Span<const AssetId> ids, TypeId expected, bool all,
                                               uint64 viewer) noexcept {
    auto acquired = AcquireScriptAssetSlot(requestSlots_, freeRequests_);
    if (!acquired) {
        return Result<uint64>::Failure(acquired.Error());
    }

    const uint32 slot = acquired.Value();
    // 원소 자리는 요청을 내기 전에 모두 잡는다(callback이 칸을 옮겨진 원소로 보지 않게).
    if (auto reserved = requestSlots_[slot].elements.TryEnsureCapacity(ids.Size()); !reserved) {
        (void)freeRequests_.TryPushBack(slot); // 자리는 칸을 만들 때 잡았다
        return Result<uint64>::Failure(reserved.Error());
    }

    RequestSlot& request = requestSlots_[slot];
    request.used = true;
    request.done = false;
    request.taken = false;
    request.all = all;
    request.value = 0;
    request.buffer = nullptr;
    request.error = 0;
    request.viewer = viewer;
    request.expected = expected;
    request.finished = 0;
    request.queued = false;
    request.flying = false;
    for (const AssetId& id : ids) {
        RequestElement element;
        element.id = id;
        static_cast<void>(request.elements.TryPushBack(Move(element))); // 자리는 위에서 잡았다
    }

    ++requestCount_;
    const uint32 generation = request.generation;
    const uint64 index = EncodeScriptAssetIndex(generation, slot);
    if (ids.Size() == 0) {
        SucceedRequest(slot); // 빈 목록은 바로 끝난 빈 배열이다(a3a-D2)
        return Result<uint64>::Success(index);
    }

    // 상한이면 대기열에서 기다린다(handle은 바로 준다 — a3b-D1).
    if (FlightsOf(viewer) >= ScriptAssetMaxLoadsPerInstance) {
        if (auto queued = queue_.TryPushBack(index); !queued) {
            FreeRequest(slot);
            return Result<uint64>::Failure(queued.Error());
        }

        requestSlots_[slot].queued = true;
        return Result<uint64>::Success(index);
    }

    if (uint32* flights = flights_.Find(viewer)) {
        ++*flights;
    } else if (auto inserted = flights_.Insert(viewer, 1u); !inserted) {
        FreeRequest(slot);
        return Result<uint64>::Failure(inserted.Error());
    }

    // 내자마자 끝나도(받지 않은 원소) VM은 기다리기 전이라 알릴 대기가 없다.
    requestSlots_[slot].flying = true;
    IssueRequest(slot);
    return Result<uint64>::Success(index);
}

void ScriptAssetBridge::IssueRequest(uint32 slot) noexcept {
    // 엔진이 받지 않은 원소는 그 원소의 실패다: 요청이 끝나면 남은 원소는 내지 않는다.
    const uint32 generation = requestSlots_[slot].generation;
    const TypeId expected = requestSlots_[slot].expected;
    for (uint32 element = 0;
         element < requestSlots_[slot].elements.Size() && !requestSlots_[slot].done; ++element) {
        AssetRequest asset;
        asset.id = requestSlots_[slot].elements[element].id;
        asset.expectedType = expected;
        AssetDiagnostic diagnostic;
        if (assets_ == nullptr) {
            // 편집 모드는 AssetManager 없이도 링크된다 — 로드할 곳이 없으니 실패다(51장 ea-D3).
            FinishElement(slot, element, Result<AssetLease>::Failure(ErrorCode::WrongContext),
                          diagnostic);
            continue;
        }

        auto ticket = assets_->RequestAsset(asset, &diagnostic);
        if (!ticket) {
            FinishElement(slot, element, Result<AssetLease>::Failure(ticket.Error()), diagnostic);
            continue;
        }

        requestSlots_[slot].elements[element].ticket = Move(ticket.Value());
        auto callback = AssetReadyCallback::TryCreate(
            detail::ScriptAssetsAllocator(),
            [link = link_, slot, generation, element](Result<AssetLease> lease,
                                                      const AssetDiagnostic& result) noexcept {
                OnLoaded(link, slot, generation, element, Move(lease), result);
            });
        if (!callback) {
            FinishElement(slot, element, Result<AssetLease>::Failure(callback.Error()),
                          AssetDiagnostic{});
            continue;
        }

        if (auto registered = assets_->OnReady(requestSlots_[slot].elements[element].ticket,
                                               TaskLane::Game, Move(callback.Value()));
            !registered) {
            FinishElement(slot, element, Result<AssetLease>::Failure(registered.Error()),
                          AssetDiagnostic{});
        }
    }
}

void ScriptAssetBridge::EndFlight(uint32 slot) noexcept {
    RequestSlot& request = requestSlots_[slot];
    if (!request.flying) {
        return;
    }

    request.flying = false;
    uint32* flights = flights_.Find(request.viewer);
    if (flights == nullptr || *flights == 0) {
        Log::Error(LogScriptAssets,
                   "Script asset bridge lost the in-flight load count of instance {Viewer}",
                   request.viewer);
        return;
    }

    if (--*flights == 0) {
        (void)flights_.Erase(request.viewer);
    }
}

uint32 ScriptAssetBridge::FlightsOf(uint64 viewer) const noexcept {
    const uint32* flights = flights_.Find(viewer);
    return flights == nullptr ? 0 : *flights;
}

void ScriptAssetBridge::AdmitQueued(uint64 viewer, bool everyViewer) noexcept {
    // 가장 오래된 것부터 본다. 낸 요청은 대기열에서 빼고 진행 수에 넣는다(내자마자 끝난 요청은
    // 진행 수를 다시 내리고 VM 대기에 알린다).
    usize at = 0;
    while (at < queue_.Size()) {
        const uint32 slot = ScriptAssetSlotOf(queue_[at]);
        RequestSlot& request = requestSlots_[slot];
        if ((!everyViewer && request.viewer != viewer) ||
            FlightsOf(request.viewer) >= ScriptAssetMaxLoadsPerInstance) {
            ++at;
            continue;
        }

        if (uint32* flights = flights_.Find(request.viewer)) {
            ++*flights;
        } else if (auto inserted = flights_.Insert(request.viewer, 1u); !inserted) {
            // 진행 수 항목을 만들 수 없다 — 대기열에 남겨 다음 프레임 끝에 다시 본다.
            Log::Warning(LogScriptAssets,
                         "Script asset bridge could not admit a queued load of instance {Viewer}: "
                         "{Error}; it stays queued until the next frame end",
                         request.viewer, ErrorCodeName(inserted.Error()));
            return;
        }

        (void)queue_.TryRemoveAt(at); // 빼기는 할당하지 않는다
        request.queued = false;
        request.flying = true;
        IssueRequest(slot);
        if (requestSlots_[slot].done) {
            NotifyDone(slot);
        }
    }
}

bool ScriptAssetBridge::FinishElement(uint32 slot, uint32 element, Result<AssetLease>&& lease,
                                      const AssetDiagnostic& diagnostic) noexcept {
    if (!lease) {
        FailRequest(slot, element, lease.Error(), diagnostic);
        EndFlight(slot);
        return true;
    }

    auto adopted = AdoptAsset(Move(lease.Value()));
    if (!adopted) {
        FailRequest(slot, element, adopted.Error(), diagnostic);
        EndFlight(slot);
        return true;
    }

    RequestSlot& request = requestSlots_[slot];
    RequestElement& done = request.elements[element];
    done.ticket = LoadTicket{}; // 결과는 에셋 표 칸의 lease가 쥔다
    done.value = MakeScriptHostValue(ScriptHostValueKind::Asset, adopted.Value());
    done.done = true;
    ++request.finished;
    if (request.finished < request.elements.Size()) {
        return false;
    }

    SucceedRequest(slot);
    EndFlight(slot);
    return true;
}

void ScriptAssetBridge::SucceedRequest(uint32 slot) noexcept {
    RequestSlot& request = requestSlots_[slot];
    request.done = true;
    request.error = 0;
    if (!request.all) {
        request.value = request.elements[0].value;
        return;
    }

    // 결과 배열은 원소 순서의 에셋 값(Ref 1)이다 — 같은 에셋은 같은 값이다(a3a-D2).
    ErrorCode error = ErrorCode::WrongContext; // runtime이 없다(닫힌 뒤 — 안전장치)
    if (runtime_ != nullptr) {
        elementValues_.Clear();
        auto reserved = elementValues_.TryEnsureCapacity(request.elements.Size());
        error = reserved ? ErrorCode::None : reserved.Error();
        if (reserved) {
            for (const RequestElement& element : request.elements) {
                static_cast<void>(elementValues_.TryPushBack(element.value));
            }

            auto made = runtime_->Session().Execution().NewContainer(
                sparks::VmBufferKind::Array,
                sparks::EncodeContainerMarker(static_cast<uint32>(sparks::BytecodeBank::Ref), 1, 0,
                                              0),
                elementValues_.View());
            if (made) {
                request.buffer = made.Value();
                return;
            }

            error = made.Error();
        }
    }

    request.error = ScriptLoadErrorCode(ErrorCode::OutOfMemory);
    Log::Warning(LogScriptAssets,
                 "Sparks LoadAll of {Count} assets loaded every asset but could not build its "
                 "result array: {Error}",
                 request.elements.Size(), ErrorCodeName(error));
}

void ScriptAssetBridge::FailRequest(uint32 slot, uint32 element, ErrorCode error,
                                    const AssetDiagnostic& diagnostic) noexcept {
    RequestSlot& request = requestSlots_[slot];
    request.done = true;
    request.value = 0;
    request.error = ScriptLoadErrorCode(error);
    // 남은 원소의 요청은 놓는다(전부 성공하거나 하나의 오류 — SL 7.3절).
    for (RequestElement& other : request.elements) {
        other.ticket = LoadTicket{};
    }

    const AssetId id = request.elements[element].id;
    if (!request.all) {
        Log::Warning(LogScriptAssets, "Sparks load of asset {Asset} failed: {Error} ({Diagnostic})",
                     id, ErrorCodeName(error), AssetDiagnosticName(diagnostic.code));
        return;
    }

    Log::Warning(LogScriptAssets,
                 "Sparks LoadAll failed at element {Element} of {Count} (asset {Asset}): {Error} "
                 "({Diagnostic}); the remaining loads are dropped",
                 element, request.elements.Size(), id, ErrorCodeName(error),
                 AssetDiagnosticName(diagnostic.code));
}

Result<uint32> ScriptAssetBridge::SlotFor(AssetId id) noexcept {
    if (const uint32* existing = assetIndex_.Find(id)) {
        return Result<uint32>::Success(*existing);
    }

    auto acquired = AcquireScriptAssetSlot(assetSlots_, freeAssets_);
    if (!acquired) {
        return acquired;
    }

    const uint32 index = acquired.Value();
    if (auto inserted = assetIndex_.Insert(id, index); !inserted) {
        (void)freeAssets_.TryPushBack(index); // 자리는 칸을 만들 때 잡았다
        return Result<uint32>::Failure(inserted.Error());
    }

    AssetSlot& slot = assetSlots_[index];
    slot.id = id;
    slot.used = true;
    slot.marked = false;
    slot.pinned = false;
    ++assetCount_;
    return Result<uint32>::Success(index);
}

bool ScriptAssetBridge::ResolveAsset(AssetSlot& slot) noexcept {
    if (slot.lease.IsValid()) {
        return true;
    }

    if (assets_ == nullptr) {
        Log::Error(LogScriptAssets,
                   "Sparks hard asset reference {Asset} could not be used: {Reason}", slot.id.value,
                   NoAssetManagerReason);
        return false;
    }

    auto lease = assets_->AcquireResidentLease(slot.id);
    if (!lease) {
        Log::Error(LogScriptAssets,
                   "Sparks hard asset reference {Asset} could not be used: the asset is not "
                   "resident ({Error}); a hard asset reference is loaded by the level or prefab "
                   "that holds the class; load it with Soft<T> otherwise",
                   slot.id.value, ErrorCodeName(lease.Error()));
        return false;
    }

    slot.lease = Move(lease.Value());
    return true;
}

Result<uint64> ScriptAssetBridge::AdoptAsset(AssetLease&& lease) noexcept {
    // 칸 키는 원본(논리) id다: 언어별 판의 lease(Asset()이 판 id)도 원본 칸에 든다. 그래서 hard
    // 리터럴 칸(원본 id)과 Load 결과가 같은 값이다(25장 29.38절 c6-D1 — Localization 6.5절 LZ5d4).
    AssetId key = lease.Asset();
    AssetId current = key;
    if (assets_ != nullptr) {
        auto source = assets_->SourceAssetOf(key);
        if (!source) {
            return Result<uint64>::Failure(source.Error());
        }

        key = source.Value();
        // 지금 언어의 판이다(새 lease가 그 판이면 칸의 옛 판을 바꾼다 — c6-D2).
        auto resolved = assets_->ResolveLocalizedAsset(key);
        if (!resolved) {
            return Result<uint64>::Failure(resolved.Error());
        }

        current = resolved.Value();
    }

    auto index = SlotFor(key);
    if (!index) {
        return Result<uint64>::Failure(index.Error());
    }

    // 같은 에셋은 칸 하나다 — 칸에 lease가 있으면 새 lease는 여기서 놓인다(칸의 lease가 상주를
    // 쥔다), 미해석 칸이면 새 lease가 그 칸을 해석한다(29.32절 c4-D4). 언어를 바꾼 뒤 칸이 옛 판을
    // 쥐고 새 lease가 지금 언어의 판이면 새 lease로 바꾼다(c6-D2 — 그 칸의 모든 값이 새 판이다).
    AssetSlot& slot = assetSlots_[index.Value()];
    if (!slot.lease.IsValid() ||
        (slot.lease.Asset() != current && lease.Asset() == current)) {
        slot.lease = Move(lease);
    }

    return Result<uint64>::Success(EncodeScriptAssetIndex(slot.generation, index.Value()));
}

void ScriptAssetBridge::FreeAsset(uint32 index) noexcept {
    AssetSlot& slot = assetSlots_[index];
    (void)assetIndex_.Erase(slot.id);
    slot.lease = AssetLease{};
    slot.id = AssetId{};
    slot.used = false;
    slot.marked = false;
    slot.pinned = false;
    slot.generation = NextScriptAssetGeneration(slot.generation);
    (void)freeAssets_.TryPushBack(index); // 자리는 칸을 만들 때 잡았다
    --assetCount_;
}

void ScriptAssetBridge::FreeRequest(uint32 index) noexcept {
    // 대기열 요청은 엔진에 내지 않고 뺀다. 진행 중이면 진행 수를 내린다(빈 자리는 다음 완료·프레임
    // 끝이 채운다 — 여기서는 내지 않는다, a3b-D1).
    if (requestSlots_[index].queued) {
        const uint64 encoded = EncodeScriptAssetIndex(requestSlots_[index].generation, index);
        for (usize at = 0; at < queue_.Size(); ++at) {
            if (queue_[at] == encoded) {
                (void)queue_.TryRemoveAt(at);
                break;
            }
        }
    }

    EndFlight(index);
    RequestSlot& request = requestSlots_[index];
    // 진행 중이면 관심을 놓는다(같은 에셋의 다른 요청은 그대로 — 원소 자리는 다시 쓴다).
    request.elements.Clear();
    if (request.buffer != nullptr) {
        if (runtime_ != nullptr) {
            runtime_->Session().Execution().Release(request.buffer);
        } else {
            Log::Error(LogScriptAssets,
                       "Script asset bridge freed a LoadAll result array after its runtime closed; "
                       "the array is left to the session ledger");
        }
    }

    request.buffer = nullptr;
    request.all = false;
    request.finished = 0;
    request.value = 0;
    request.error = 0;
    request.viewer = 0;
    request.expected = TypeId{};
    request.queued = false;
    request.used = false;
    request.done = false;
    request.taken = false;
    request.generation = NextScriptAssetGeneration(request.generation);
    (void)freeRequests_.TryPushBack(index); // 자리는 칸을 만들 때 잡았다
    --requestCount_;
}

void ScriptAssetBridge::ReleaseAll() noexcept {
    for (uint32 index = 0; index < requestSlots_.Size(); ++index) {
        if (requestSlots_[index].used) {
            FreeRequest(index);
        }
    }

    for (uint32 index = 0; index < assetSlots_.Size(); ++index) {
        if (assetSlots_[index].used) {
            FreeAsset(index);
        }
    }
}

} // namespace rocks
