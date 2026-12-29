#include <WorldIntegration/Rendering/RenderTargetDrawing.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RendererFramePacket.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include "SceneFrameTime.h"

// Docs/Design/RenderTargetTexture 7장.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderTargetDrawing{"WorldIntegration.RenderTargets"};

// 이 수를 넘게 다른 실패가 쌓이면 기억을 비운다. 그 뒤에는 한 번 더 알릴 수 있다.
constexpr usize MaxReportedFailures = 256;

// 머티리얼의 셰이더가 target을 텍스처로 읽는가다. 다른 값으로 바꿔 아무 셰이더도 읽지 않는 기본
// 텍스처는 세지 않는다(기본값이 A인 파라미터를 B로 바꾸고 A에 그리는 것은 맞는 사용이다).
bool ReadsTarget(const MaterialRenderInfo& info, const RenderTargetRef& target) noexcept {
    const render::RenderMaterialDesc& desc = *info.desc;
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
            if (!material::ReadsReferencedTextures(artifact.textures[slot].kind)) {
                continue;
            }

            const uint32 texture =
                material::MaterialTextureReference(artifact, desc.parameters, slot);
            if (texture == material::NoMaterialReference) {
                continue;
            }

            const bool reads = target.IsRuntime()
                                   ? texture < info.renderTargets.Size() &&
                                         info.renderTargets[texture] == target.runtime
                                   : texture < info.textureAssets.Size() &&
                                         info.textureAssets[texture] == target.asset;
            if (reads) {
                return true;
            }
        }
    }

    return false;
}

// 실패의 까닭을 사람이 고칠 수 있게 적는다.
StringView FailureHint(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::InvalidArgument:
        return "the material must be a Surface or User Interface material and must not read the "
               "render target it draws to";
    case ErrorCode::UnsupportedCapability:
        return "turn on the material's Render Target Quad usage and cook it again; parameter "
               "collections are not supported yet";
    case ErrorCode::StaleHandle:
        return "the render target was reshaped before the draw finished";
    case ErrorCode::Destroyed:
        return "the device or the draw's result was lost, so the draw may or may not be there";
    case ErrorCode::DependencyFailed:
        return "the material, one of its textures or its shaders failed to load";
    default:
        return "see the other render messages";
    }
}

render::RenderTargetDrawTarget DrawTargetOf(const RenderTargetWriteTarget& target) noexcept {
    render::RenderTargetDrawTarget out;
    out.texture = render::RenderTextureRef{target.handle.slot};
    out.dimension = target.dimension;
    out.format = target.format;
    out.width = target.width;
    out.height = target.height;
    out.depth = target.depth;
    out.slices = target.slices;
    out.mips = target.mips;
    out.hasStorageUsage =
        graphics::HasTextureUsage(target.desc.usage, graphics::TextureUsage::Storage);
    return out;
}

} // namespace

RenderTargetDrawing::RenderTargetDrawing(Allocator& allocator, RenderTargetScene& targets) noexcept
    : targets_(targets), queue_(allocator), held_(allocator), reported_(allocator) {
}

RenderTargetDrawing::~RenderTargetDrawing() noexcept {
    Detach(false);
}

void RenderTargetDrawing::Attach(RenderSceneConnection& connection, RuntimeMaterialStore& materials,
                                 const World* world) noexcept {
    Detach(true);
    connection_ = &connection;
    materials_ = &materials;
    world_ = world;
}

void RenderTargetDrawing::Detach(bool callsDone) noexcept {
    if (connection_ == nullptr || isClosing_) {
        return;
    }

    isClosing_ = true;
    queue_.FailAll(ErrorCode::Cancelled);
    RenderTargetDrawQueue::Entry entry;
    while (queue_.TakeFinished(entry)) {
        Finish(entry, callsDone);
    }

    while (!held_.IsEmpty()) {
        ReleaseHeld(held_.Size() - 1);
    }

    connection_ = nullptr;
    materials_ = nullptr;
    world_ = nullptr;
    isClosing_ = false;
}

void RenderTargetDrawing::RequireClosedFrame() const noexcept {
    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderTargetDrawing,
                   "A render target draw was requested between BuildFrame and Commit");
    }
}

Result<RenderTargetWriteTarget> RenderTargetDrawing::OpenTarget(const RenderTargetRef& target,
                                                                bool isClear) const noexcept {
    using Opened = Result<RenderTargetWriteTarget>;
    auto opened = targets_.WriteTarget(target);
    if (!opened || isClear) {
        return opened;
    }

    if (opened.Value().dimension != graphics::TextureDimension::Texture2D) {
        return Opened::Failure(ErrorCode::TypeMismatch);
    }

    if (opened.Value().isInteger) {
        return Opened::Failure(ErrorCode::Unsupported);
    }

    return opened.Value().supportsBlend ? Move(opened)
                                        : Opened::Failure(ErrorCode::UnsupportedCapability);
}

Result<uint64> RenderTargetDrawing::Draw(const RenderTargetRef& target,
                                         const SceneMaterialRef& material,
                                         RenderTargetDrawDone&& done) noexcept {
    using Drawn = Result<uint64>;
    if (connection_ == nullptr || isClosing_) {
        return Drawn::Failure(ErrorCode::Unsupported);
    }

    RequireClosedFrame();
    if (target.IsNull() || material.IsNull()) {
        return Drawn::Failure(ErrorCode::InvalidArgument);
    }

    if (queue_.LiveCount() >= RenderTargetDrawQueue::Capacity) {
        return Drawn::Failure(ErrorCode::CapacityExceeded);
    }

    // 아무도 쓰지 않던 에셋은 사용자를 더해야 읽기 시작한다.
    if (auto used = targets_.AddUser(target); !used) {
        return Drawn::Failure(used.Error());
    }

    // 읽는 중인 대상은 받아 두고 기다린다.
    auto opened = OpenTarget(target, false);
    if (!opened && opened.Error() != ErrorCode::NotReady) {
        (void)targets_.Release(target);
        return Drawn::Failure(opened.Error());
    }

    auto held = HoldMaterial(material);
    if (!held) {
        (void)targets_.Release(target);
        return Drawn::Failure(held.Error());
    }

    RenderTargetDrawQueue::Entry entry;
    entry.number = RenderTargetDrawQueue::NextNumber();
    entry.target = target;
    entry.targetVersion = opened ? opened.Value().version : 0;
    entry.material = held.Value();
    entry.source = material;
    entry.done = Move(done);
    FillTime(entry);
    const uint64 number = entry.number;
    if (auto added = queue_.Add(Move(entry)); !added) {
        DropMaterial(held.Value());
        (void)targets_.Release(target);
        return Drawn::Failure(added.Error());
    }

    return Drawn::Success(number);
}

Result<void> RenderTargetDrawing::Clear(const RenderTargetRef& target,
                                        const LinearColor& color) noexcept {
    if (connection_ == nullptr || isClosing_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    RequireClosedFrame();
    if (auto used = targets_.AddUser(target); !used) {
        return used;
    }

    // 읽는 중인 대상은 받아 두고 기다린다.
    auto opened = OpenTarget(target, true);
    if (!opened && opened.Error() != ErrorCode::NotReady) {
        (void)targets_.Release(target);
        return Result<void>::Failure(opened.Error());
    }

    RenderTargetDrawQueue::Entry entry;
    entry.number = RenderTargetDrawQueue::NextNumber();
    entry.isClear = true;
    entry.target = target;
    entry.targetVersion = opened ? opened.Value().version : 0;
    entry.color = color;
    auto added = queue_.Add(Move(entry));
    if (!added) {
        (void)targets_.Release(target);
    }

    return added;
}

void RenderTargetDrawing::Cancel(uint64 number) noexcept {
    if (connection_ == nullptr) {
        return;
    }

    RequireClosedFrame();
    (void)queue_.Cancel(number);
}

void RenderTargetDrawing::FillTime(RenderTargetDrawQueue::Entry& entry) const noexcept {
    if (world_ == nullptr) {
        return;
    }

    const SceneFrameTime time = MakeSceneFrameTime(*world_);
    entry.time = time.time;
    entry.realTime = time.realTime;
    entry.deltaTime = time.deltaTime;
}

// --- 머티리얼 ---

RenderTargetDrawing::HeldMaterial*
RenderTargetDrawing::FindHeld(const SceneMaterialRef& material) noexcept {
    for (HeldMaterial& held : held_) {
        if (held.material == material) {
            return &held;
        }
    }

    return nullptr;
}

Result<usize> RenderTargetDrawing::AddHeld(const SceneMaterialRef& material,
                                           AssetId parent) noexcept {
    if (auto reserved = held_.TryEnsureCapacity(held_.Size() + 1); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    auto used = connection_->UseMaterial(material);
    if (!used) {
        return Result<usize>::Failure(used.Error());
    }

    (void)held_.TryPushBack(HeldMaterial{material, parent, used.Value(), 0, 0});
    return Result<usize>::Success(held_.Size() - 1);
}

Result<usize> RenderTargetDrawing::HoldCopy(RuntimeMaterialId source) noexcept {
    const RuntimeMaterialStore::Record* record = materials_->Find(source);
    if (record == nullptr) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const AssetId parent = record->parent;
    usize found = held_.Size();
    for (usize index = 0; index < held_.Size(); ++index) {
        if (held_[index].users == 0 && held_[index].material.IsRuntime() &&
            held_[index].parent == parent) {
            found = index;
            break;
        }
    }

    if (found == held_.Size()) {
        auto created = materials_->Create(parent);
        if (!created) {
            return Result<usize>::Failure(created.Error());
        }

        auto added = AddHeld(created.Value(), parent);
        if (!added) {
            (void)materials_->Release(created.Value());
            return added;
        }

        found = added.Value();
    }

    // 실패하면 사본은 값이 빈 채 다음 요청을 기다린다.
    if (auto captured = materials_->CaptureValues(source, held_[found].material.runtime);
        !captured) {
        return Result<usize>::Failure(captured.Error());
    }

    return Result<usize>::Success(found);
}

Result<SceneMaterialRef>
RenderTargetDrawing::HoldMaterial(const SceneMaterialRef& material) noexcept {
    using Held = Result<SceneMaterialRef>;
    HeldMaterial* held = material.IsRuntime() ? nullptr : FindHeld(material);
    if (held == nullptr) {
        auto added =
            material.IsRuntime() ? HoldCopy(material.runtime) : AddHeld(material, AssetId{});
        if (!added) {
            return Held::Failure(added.Error());
        }

        held = &held_[added.Value()];
    }

    ++held->users;
    held->idleFrames = 0;
    return Held::Success(held->material);
}

void RenderTargetDrawing::DropMaterial(const SceneMaterialRef& material) noexcept {
    HeldMaterial* held = FindHeld(material);
    if (held == nullptr) {
        return;
    }

    --held->users;
    held->idleFrames = 0;
    if (material.IsRuntime()) {
        // 값이 가리키던 render target의 사용자로 남지 않는다.
        (void)materials_->ClearAll(material.runtime);
    }
}

void RenderTargetDrawing::ReleaseHeld(usize index) noexcept {
    const SceneMaterialRef material = held_[index].material;
    (void)held_.TryRemoveAtSwap(index);
    connection_->UnuseMaterial(material);
    if (material.IsRuntime()) {
        (void)materials_->Release(material.runtime);
    }
}

// --- 프레임 ---

Result<void> RenderTargetDrawing::Prepare(RenderTargetDrawQueue::Entry& entry,
                                          render::RenderTargetDrawRequest& out) noexcept {
    auto opened = OpenTarget(entry.target, entry.isClear);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const RenderTargetWriteTarget& target = opened.Value();
    if (entry.targetVersion == 0) {
        entry.targetVersion = target.version;
    }

    if (entry.targetVersion != target.version) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    out.number = entry.number;
    out.target = DrawTargetOf(target);
    if (entry.isClear) {
        // 모든 mip을 지우므로 만들 mip이 없다.
        out.kind = render::RenderTargetDrawKind::Clear;
        out.color = entry.color;
        return Result<void>::Success();
    }

    // 한 번 그린 그림이 남으므로 흐린 텍스처로 그리지 않는다. 큰 mip을 읽지 못하는 것은 기다려도
    // 낫지 않으므로 화면의 물체처럼 있는 mip으로 그린다.
    auto latest = connection_->RequireLatestMaterial(entry.material, MissingMips::UseResident);
    if (!latest) {
        return latest;
    }

    MaterialRenderInfo info;
    const HeldMaterial* held = FindHeld(entry.material);
    if (held == nullptr || !connection_->FindMaterial(entry.material, info) ||
        info.desc == nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (ReadsTarget(info, entry.target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.kind = render::RenderTargetDrawKind::Material;
    out.generatesMips = target.autoGenerateMips;
    out.nearestMips = target.mipsFilter == render::MipGenerationFilter::Nearest;
    out.material = held->id;
    out.time = entry.time;
    out.realTime = entry.realTime;
    out.deltaTime = entry.deltaTime;
    return Result<void>::Success();
}

Result<void> RenderTargetDrawing::Build(FrameArena& arena,
                                        render::RendererFramePacket& packet) noexcept {
    // 앞 BuildFrame이 도중에 실패했으면 Commit 없이 여기로 온다.
    queue_.Commit(false);
    if (connection_ == nullptr || !queue_.CanSend()) {
        return Result<void>::Success();
    }

    auto requests = arena.TryNewArray<render::RenderTargetDrawRequest>(queue_.LiveCount());
    if (!requests) {
        return Result<void>::Failure(requests.Error());
    }

    usize count = 0;
    bool isBlocked = false;
    for (RenderTargetDrawQueue::Entry& entry : queue_.Entries()) {
        if (entry.state != RenderTargetDrawQueue::State::Waiting) {
            continue;
        }

        if (isBlocked) {
            // 차례가 왔을 때 처음부터 기다리지 않게 텍스처를 미리 올린다. 지우기는 null이다.
            connection_->RequireFullTextures(entry.material);
            continue;
        }

        render::RenderTargetDrawRequest request;
        if (auto prepared = Prepare(entry, request); !prepared) {
            // 앞 요청이 기다리면 뒤 요청도 기다린다.
            if (prepared.Error() == ErrorCode::NotReady) {
                isBlocked = true;
                continue;
            }

            RenderTargetDrawQueue::Fail(entry, prepared.Error());
            continue;
        }

        requests.Value()[count++] = request;
        RenderTargetDrawQueue::Load(entry);
    }

    packet.targetDraws.requests =
        Span<const render::RenderTargetDrawRequest>(requests.Value().Data(), count);
    packet.targetDraws.oldestLive = queue_.OldestLive();
    return Result<void>::Success();
}

void RenderTargetDrawing::Commit(bool accepted) noexcept {
    queue_.Commit(accepted);
}

bool RenderTargetDrawing::Deliver(uint64 number, ErrorCode error, bool isWritten) noexcept {
    return queue_.Deliver(number, error, isWritten);
}

void RenderTargetDrawing::LoseSent() noexcept {
    queue_.LoseSent();
}

void RenderTargetDrawing::LoseDevice() noexcept {
    queue_.FailAll(ErrorCode::Destroyed);
}

void RenderTargetDrawing::CountWait() noexcept {
    const RenderTargetDrawQueue::Entry* oldest = queue_.OldestLiveEntry();
    const uint64 number = oldest != nullptr ? oldest->number : 0;
    if (number != waitedNumber_) {
        waitedNumber_ = number;
        waitedFrames_ = 0;
    }

    if (oldest == nullptr || waitedFrames_ > WaitWarningFrames ||
        ++waitedFrames_ != WaitWarningFrames + 1) {
        return;
    }

    if (oldest->isClear) {
        Log::Warning(LogRenderTargetDrawing,
                     "Clearing render target {Target} has waited {Frames} frames; later draws of "
                     "this world wait too",
                     oldest->target, WaitWarningFrames);
        return;
    }

    Log::Warning(LogRenderTargetDrawing,
                 "Drawing material {Material} to render target {Target} has waited {Frames} "
                 "frames; the target, the material, its textures or its shaders are not ready, and "
                 "later draws of this world wait too",
                 LoggedMaterial(*oldest), oldest->target, WaitWarningFrames);
}

void RenderTargetDrawing::RunFinished() noexcept {
    CountWait();
    RenderTargetDrawQueue::Entry entry;
    while (queue_.TakeFinished(entry)) {
        Finish(entry, true);
    }

    for (usize index = held_.Size(); index > 0; --index) {
        HeldMaterial& held = held_[index - 1];
        if (held.users == 0 && ++held.idleFrames > MaterialIdleFrames) {
            ReleaseHeld(index - 1);
        }
    }
}

void RenderTargetDrawing::Finish(RenderTargetDrawQueue::Entry& entry, bool callsDone) noexcept {
    ErrorCode error = entry.error;
    if (entry.mayBeWritten) {
        // 모양이 바뀌었으면 새 텍스처에는 아무도 쓰지 않았다.
        auto target = targets_.WriteTarget(entry.target);
        if (target && target.Value().version == entry.targetVersion) {
            (void)targets_.FinishWrite(entry.target, RenderTargetMips::UpToDate);
        } else if (error == ErrorCode::None) {
            error = ErrorCode::StaleHandle;
        }
    }

    if (!entry.isClear) {
        DropMaterial(entry.material);
    }

    if (!entry.isCancelled && error != ErrorCode::None && error != ErrorCode::Cancelled) {
        ReportFailure(entry, error);
    }

    if (callsDone && !entry.isCancelled && entry.done) {
        entry.done(error == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(error));
    }

    // done이 대상을 읽을 수 있게 그 뒤에 놓는다.
    (void)targets_.Release(entry.target);
}

void RenderTargetDrawing::ReportFailure(const RenderTargetDrawQueue::Entry& entry,
                                        ErrorCode error) noexcept {
    const Failure failure{entry.target, entry.source, error};
    for (const Failure& known : reported_) {
        if (known == failure) {
            return;
        }
    }

    if (reported_.Size() >= MaxReportedFailures) {
        reported_.Clear();
    }

    (void)reported_.TryPushBack(failure);
    if (entry.isClear) {
        Log::Error(LogRenderTargetDrawing,
                   "Clearing render target {Target} failed: {Error}; {Hint}", entry.target,
                   ErrorCodeName(error), FailureHint(error));
        return;
    }

    Log::Error(LogRenderTargetDrawing,
               "Drawing material {Material} to render target {Target} failed: {Error}; {Hint}",
               LoggedMaterial(entry), entry.target, ErrorCodeName(error), FailureHint(error));
}

AssetId
RenderTargetDrawing::LoggedMaterial(const RenderTargetDrawQueue::Entry& entry) const noexcept {
    if (!entry.source.IsRuntime() || materials_ == nullptr) {
        return entry.source.asset;
    }

    // 원본을 놓았으면 그릴 사본에서 부모를 찾는다.
    const RuntimeMaterialStore::Record* record = materials_->Find(entry.source.runtime);
    if (record == nullptr) {
        record = materials_->Find(entry.material.runtime);
    }

    return record != nullptr ? record->parent : AssetId{};
}

} // namespace rocks
