#include <ScriptAssets/ScriptAssetBridge.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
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

ScriptAssetBridge::ScriptAssetBridge(AssetManager* assets) noexcept
    : assets_(assets), assetSlots_(detail::ScriptAssetsAllocator()),
      freeAssets_(detail::ScriptAssetsAllocator()), assetIndex_(detail::ScriptAssetsAllocator()),
      requestSlots_(detail::ScriptAssetsAllocator()),
      freeRequests_(detail::ScriptAssetsAllocator()), loadTypes_(detail::ScriptAssetsAllocator()) {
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

Result<void> ScriptAssetBridge::Collect() noexcept {
    if (runtime_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (AssetSlot& slot : assetSlots_) {
        slot.marked = false;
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

    // 아직 꺼내지 않은(또는 꺼낸) 요청 결과도 쥔 값이다 — 요청 handle이 살아 있는 동안 유지한다.
    for (const RequestSlot& request : requestSlots_) {
        if (request.used && request.done && request.value != 0) {
            if (AssetSlot* slot = FindAsset(ScriptHostValueIndexOf(request.value))) {
                slot->marked = true;
            }
        }
    }

    for (uint32 index = 0; index < assetSlots_.Size(); ++index) {
        if (assetSlots_[index].used && !assetSlots_[index].marked) {
            FreeAsset(index);
        }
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

    const ScriptLanguageFunction load{SoftLoadName, &bridge, &ScriptAssetBridge::BindLoad,
                                      &ScriptAssetBridge::CallLoad};
    if (auto registered = runtime.RegisterLanguageFunction(load); !registered) {
        reason.AppendFormat("the host function '{}' could not be registered ({})", SoftLoadName,
                            ErrorCodeName(registered.Error()));
        return registered;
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
    if (bridge.assets_ == nullptr) {
        Log::Warning(LogScriptAssets,
                     "Engine write of asset {Asset} to a Sparks asset value was refused: {Reason}",
                     asset.value, NoAssetManagerReason);
        return false;
    }

    // 이미 에셋 표에 있으면 그 칸이다(같은 에셋은 같은 값 — a1-D3).
    if (const uint32* existing = bridge.assetIndex_.Find(asset)) {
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
                     "asset table could not grow ({Error})",
                     asset.value, ErrorCodeName(adopted.Error()));
        return false;
    }

    index = adopted.Value();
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
                                                          uint64& value, uint64& error) noexcept {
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
    value = request->value;
    error = request->error;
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

    if (bridge.assets_ == nullptr) {
        reason.Append(NoAssetManagerReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    if (typeArgument == TypeId{} || !bridge.IsAssetType(typeArgument)) {
        reason.Append(
            "the load type argument is not a registered asset class (derived from Asset)");
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < bridge.loadTypes_.Size(); ++index) {
        if (bridge.loadTypes_[index] == typeArgument) {
            return Result<uint64>::Success(index);
        }
    }

    if (auto added = bridge.loadTypes_.TryPushBack(typeArgument); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(bridge.loadTypes_.Size() - 1);
}

sparks::VmFaultKind ScriptAssetBridge::CallLoad(void* context, uint64 value,
                                                sparks::VmHostCall& call) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
    if (bridge.assets_ == nullptr || value >= bridge.loadTypes_.Size() ||
        call.Scalars().Size() < 2 || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const AssetId id{ScriptHost::AssetOfSlots(call.Scalars()[0], call.Scalars()[1])};
    auto started = bridge.StartRequest(id, bridge.loadTypes_[value]);
    if (!started) {
        call.Fail(started.Error());
        return sparks::VmFaultKind::None;
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::LoadRequest, started.Value());
    return sparks::VmFaultKind::None;
}

void ScriptAssetBridge::OnFrameEnd(void* context, ScriptRuntime&) noexcept {
    ScriptAssetBridge& bridge = *static_cast<ScriptAssetBridge*>(context);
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
    bridge.runtime_ = nullptr;
}

void ScriptAssetBridge::OnLoaded(const SharedPtr<Link>& link, uint32 slot, uint32 generation,
                                 Result<AssetLease>&& lease,
                                 const AssetDiagnostic& diagnostic) noexcept {
    ScriptAssetBridge* bridge = link ? link->bridge : nullptr;
    if (bridge == nullptr || slot >= bridge->requestSlots_.Size()) {
        return; // bridge가 먼저 소멸했다 — lease는 여기서 놓인다
    }

    const RequestSlot& request = bridge->requestSlots_[slot];
    if (!request.used || request.generation != generation || request.done) {
        return; // 놓인 요청의 취소 통지다
    }

    bridge->FinishRequest(slot, Move(lease), diagnostic);
    if (bridge->runtime_ != nullptr) {
        const RequestSlot& done = bridge->requestSlots_[slot];
        bridge->runtime_->Session().CompleteLoad(
            MakeScriptHostValue(ScriptHostValueKind::LoadRequest,
                                EncodeScriptAssetIndex(generation, slot)),
            done.value, done.error);
    }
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

Result<uint64> ScriptAssetBridge::StartRequest(const AssetId& id, TypeId expected) noexcept {
    auto acquired = AcquireScriptAssetSlot(requestSlots_, freeRequests_);
    if (!acquired) {
        return Result<uint64>::Failure(acquired.Error());
    }

    const uint32 slot = acquired.Value();
    RequestSlot& request = requestSlots_[slot];
    request.used = true;
    request.done = false;
    request.taken = false;
    request.value = 0;
    request.error = 0;
    request.id = id;
    ++requestCount_;
    const uint32 generation = request.generation;
    const uint64 index = EncodeScriptAssetIndex(generation, slot);

    AssetRequest asset;
    asset.id = id;
    asset.expectedType = expected;
    AssetDiagnostic diagnostic;
    auto ticket = assets_->RequestAsset(asset, &diagnostic);
    if (!ticket) {
        // 엔진이 요청을 받지 않았다: 이미 끝난 요청이다(VM은 기다리기 전이라 알릴 대기가 없다).
        FinishRequest(slot, Result<AssetLease>::Failure(ticket.Error()), diagnostic);
        return Result<uint64>::Success(index);
    }

    request.ticket = Move(ticket.Value());
    auto callback = AssetReadyCallback::TryCreate(
        detail::ScriptAssetsAllocator(),
        [link = link_, slot, generation](Result<AssetLease> lease,
                                         const AssetDiagnostic& result) noexcept {
            OnLoaded(link, slot, generation, Move(lease), result);
        });
    if (!callback) {
        FreeRequest(slot);
        return Result<uint64>::Failure(callback.Error());
    }

    if (auto registered =
            assets_->OnReady(requestSlots_[slot].ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        FinishRequest(slot, Result<AssetLease>::Failure(registered.Error()), AssetDiagnostic{});
    }

    return Result<uint64>::Success(index);
}

void ScriptAssetBridge::FinishRequest(uint32 slot, Result<AssetLease>&& lease,
                                      const AssetDiagnostic& diagnostic) noexcept {
    RequestSlot& request = requestSlots_[slot];
    request.done = true;
    request.ticket = LoadTicket{}; // 결과는 에셋 표 칸의 lease가 쥔다
    ErrorCode error = ErrorCode::None;
    if (lease) {
        auto adopted = AdoptAsset(Move(lease.Value()));
        if (adopted) {
            requestSlots_[slot].value =
                MakeScriptHostValue(ScriptHostValueKind::Asset, adopted.Value());
            requestSlots_[slot].error = 0;
            return;
        }

        error = adopted.Error();
    } else {
        error = lease.Error();
    }

    RequestSlot& failed = requestSlots_[slot];
    failed.value = 0;
    failed.error = ScriptLoadErrorCode(error);
    Log::Warning(LogScriptAssets, "Sparks load of asset {Asset} failed: {Error} ({Diagnostic})",
                 failed.id, ErrorCodeName(error), AssetDiagnosticName(diagnostic.code));
}

Result<uint64> ScriptAssetBridge::AdoptAsset(AssetLease&& lease) noexcept {
    const AssetId id = lease.Asset();
    if (const uint32* existing = assetIndex_.Find(id)) {
        // 같은 에셋은 칸 하나다 — 새 lease는 여기서 놓인다(칸의 lease가 상주를 쥔다).
        const AssetSlot& slot = assetSlots_[*existing];
        return Result<uint64>::Success(EncodeScriptAssetIndex(slot.generation, *existing));
    }

    auto acquired = AcquireScriptAssetSlot(assetSlots_, freeAssets_);
    if (!acquired) {
        return Result<uint64>::Failure(acquired.Error());
    }

    const uint32 index = acquired.Value();
    if (auto inserted = assetIndex_.Insert(id, index); !inserted) {
        (void)freeAssets_.TryPushBack(index); // 자리는 칸을 만들 때 잡았다
        return Result<uint64>::Failure(inserted.Error());
    }

    AssetSlot& slot = assetSlots_[index];
    slot.lease = Move(lease);
    slot.id = id;
    slot.used = true;
    slot.marked = false;
    ++assetCount_;
    return Result<uint64>::Success(EncodeScriptAssetIndex(slot.generation, index));
}

void ScriptAssetBridge::FreeAsset(uint32 index) noexcept {
    AssetSlot& slot = assetSlots_[index];
    (void)assetIndex_.Erase(slot.id);
    slot.lease = AssetLease{};
    slot.id = AssetId{};
    slot.used = false;
    slot.marked = false;
    slot.generation = NextScriptAssetGeneration(slot.generation);
    (void)freeAssets_.TryPushBack(index); // 자리는 칸을 만들 때 잡았다
    --assetCount_;
}

void ScriptAssetBridge::FreeRequest(uint32 index) noexcept {
    RequestSlot& request = requestSlots_[index];
    request.ticket = LoadTicket{}; // 진행 중이면 관심을 놓는다(같은 에셋의 다른 요청은 그대로)
    request.id = AssetId{};
    request.value = 0;
    request.error = 0;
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
