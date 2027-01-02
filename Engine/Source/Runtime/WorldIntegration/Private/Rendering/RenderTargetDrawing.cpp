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
        return "turn on the material's Render Target Quad usage and cook it again; also cook it "
               "again when a parameter collection it reads was changed or deleted";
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

// 머티리얼이 아닌 요청의 까닭이다.
StringView FailureHint(RenderTargetDrawQueue::Kind kind, ErrorCode error) noexcept {
    if (kind == RenderTargetDrawQueue::Kind::Passes) {
        switch (error) {
        case ErrorCode::InvalidArgument:
            return "the drawing must not read the render target it draws to";
        case ErrorCode::DependencyFailed:
            return "a font, a texture, a material or a shader of the drawing failed to load";
        default:
            return FailureHint(error);
        }
    }

    return error == ErrorCode::InvalidArgument
               ? StringView("the region, the mip or the shapes do not match")
               : FailureHint(error);
}

// 로그 문장의 첫 낱말이다.
StringView ActionName(RenderTargetDrawQueue::Kind kind) noexcept {
    switch (kind) {
    case RenderTargetDrawQueue::Kind::Clear:
        return "Clearing";
    case RenderTargetDrawQueue::Kind::Copy:
        return "Copying to";
    case RenderTargetDrawQueue::Kind::Upload:
        return "Uploading to";
    case RenderTargetDrawQueue::Kind::Read:
        return "Reading";
    default:
        return "Drawing to";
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
    : allocator_(allocator), targets_(targets), queue_(allocator), held_(allocator),
      reported_(allocator), groups_(allocator) {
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

    // 열린 묶음은 없어진다. 끝낸 묶음은 남은 요청이 없으므로 모두 끝난다.
    for (Group& group : groups_) {
        DropReads(group);
        group.error = group.error == ErrorCode::None ? ErrorCode::Cancelled : group.error;
        if (group.number == openGroup_ || !callsDone) {
            group.done = RenderTargetDrawDone{};
        }
    }

    openGroup_ = 0;
    protected_ = RenderTargetRef{};
    FinishGroups(RenderTargetDrawQueue::NextNumber());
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

Result<RenderTargetWriteTarget>
RenderTargetDrawing::OpenTarget(const RenderTargetRef& target,
                                RenderTargetDrawQueue::Kind kind) const noexcept {
    using Opened = Result<RenderTargetWriteTarget>;
    const bool blends = kind == RenderTargetDrawQueue::Kind::Material ||
                        kind == RenderTargetDrawQueue::Kind::Passes;
    auto opened = targets_.WriteTarget(target);
    if (!opened || (!blends && kind != RenderTargetDrawQueue::Kind::Copy)) {
        return opened;
    }

    if (opened.Value().dimension != graphics::TextureDimension::Texture2D) {
        return Opened::Failure(ErrorCode::TypeMismatch);
    }

    if (!blends) {
        return opened;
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
    if (target.IsNull() || material.IsNull() || IsProtected(target)) {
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
    auto opened = OpenTarget(target, RenderTargetDrawQueue::Kind::Material);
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
    entry.group = openGroup_;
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

Result<void> RenderTargetDrawing::AddEntry(RenderTargetDrawQueue::Entry&& entry,
                                           uint64* number) noexcept {
    using Added = Result<void>;
    if (connection_ == nullptr || isClosing_) {
        return Added::Failure(ErrorCode::Unsupported);
    }

    RequireClosedFrame();
    const RenderTargetRef target = entry.target;
    // 읽기는 대상을 바꾸지 않는다.
    if (entry.kind != RenderTargetDrawQueue::Kind::Read && IsProtected(target)) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (auto used = targets_.AddUser(target); !used) {
        return used;
    }

    // 읽는 중인 대상은 받아 두고 기다린다.
    auto opened = OpenTarget(target, entry.kind);
    if (!opened && opened.Error() != ErrorCode::NotReady) {
        (void)targets_.Release(target);
        return Added::Failure(opened.Error());
    }

    entry.number = RenderTargetDrawQueue::NextNumber();
    entry.targetVersion = opened ? opened.Value().version : 0;
    entry.group = openGroup_;
    if (number != nullptr) {
        *number = entry.number;
    }

    auto added = queue_.Add(Move(entry));
    if (!added) {
        (void)targets_.Release(target);
    }

    return added;
}

Result<uint64> RenderTargetDrawing::DrawPasses(const RenderTargetRef& target,
                                               UniquePtr<RenderTargetPassSource>&& passes,
                                               RenderTargetDrawDone&& done) noexcept {
    using Drawn = Result<uint64>;
    // 실패해도 지운다.
    RenderTargetDrawQueue::Entry entry;
    entry.passes = Move(passes);
    if (connection_ == nullptr || isClosing_) {
        return Drawn::Failure(ErrorCode::Unsupported);
    }

    if (target.IsNull() || !entry.passes || entry.passes->ReadsTarget(target)) {
        return Drawn::Failure(ErrorCode::InvalidArgument);
    }

    entry.kind = RenderTargetDrawQueue::Kind::Passes;
    entry.target = target;
    entry.done = Move(done);
    FillTime(entry);
    uint64 number = 0;
    auto added = AddEntry(Move(entry), &number);
    return added ? Drawn::Success(number) : Drawn::Failure(added.Error());
}

Result<void> RenderTargetDrawing::Clear(const RenderTargetRef& target,
                                        const LinearColor& color) noexcept {
    RenderTargetDrawQueue::Entry entry;
    entry.kind = RenderTargetDrawQueue::Kind::Clear;
    entry.target = target;
    entry.color = color;
    return AddEntry(Move(entry));
}

Result<void> RenderTargetDrawing::Copy(const RenderTargetRef& destination,
                                       const RenderTargetRef& source) noexcept {
    using Copied = Result<void>;
    if (connection_ == nullptr || isClosing_) {
        return Copied::Failure(ErrorCode::Unsupported);
    }

    if (destination.IsNull() || source.IsNull() || destination == source) {
        return Copied::Failure(ErrorCode::InvalidArgument);
    }

    if (auto used = targets_.AddUser(source); !used) {
        return used;
    }

    auto opened = OpenTarget(source, RenderTargetDrawQueue::Kind::Copy);
    if (!opened && opened.Error() != ErrorCode::NotReady) {
        (void)targets_.Release(source);
        return Copied::Failure(opened.Error());
    }

    RenderTargetDrawQueue::Entry entry;
    entry.kind = RenderTargetDrawQueue::Kind::Copy;
    entry.target = destination;
    entry.copySource = source;
    entry.copySourceVersion = opened ? opened.Value().version : 0;
    auto added = AddEntry(Move(entry));
    if (!added) {
        (void)targets_.Release(source);
    }

    return added;
}

// --- 묶음 ---

Result<uint64> RenderTargetDrawing::BeginGroup() noexcept {
    using Begun = Result<uint64>;
    if (connection_ == nullptr || isClosing_) {
        return Begun::Failure(ErrorCode::Unsupported);
    }

    RequireClosedFrame();
    if (IsGroupOpen()) {
        return Begun::Failure(ErrorCode::Busy);
    }

    const uint64 number = RenderTargetDrawQueue::NextNumber();
    if (auto added = groups_.TryPushBack(
            Group{number, ErrorCode::None, Array<uint64>(allocator_), RenderTargetDrawDone{}});
        !added) {
        return Begun::Failure(added.Error());
    }

    openGroup_ = number;
    protected_ = RenderTargetRef{};
    return Begun::Success(number);
}

Result<void> RenderTargetDrawing::EndGroup(RenderTargetDrawDone&& done) noexcept {
    Group* group = FindGroup(openGroup_);
    if (group == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RequireClosedFrame();
    group->done = Move(done);
    if (group->error != ErrorCode::None) {
        // 실패한 뒤에 부른 것도 버린다.
        queue_.DropGroup(openGroup_, false);
    }

    openGroup_ = 0;
    protected_ = RenderTargetRef{};
    // 앞선 요청이 없으면 이번 프레임의 packet이 바로 그리기를 싣는다. 끝난 것은 다음 RunFinished가
    // 마무리한다. 부른 쪽 안에서 done을 부르지 않는다.
    (void)RunTransfers();
    return Result<void>::Success();
}

void RenderTargetDrawing::CancelGroup(uint64 number) noexcept {
    Group* group = FindGroup(number);
    if (group == nullptr) {
        return;
    }

    RequireClosedFrame();
    if (number == openGroup_) {
        openGroup_ = 0;
        protected_ = RenderTargetRef{};
    }

    DropReads(*group);
    (void)groups_.TryRemoveAt(static_cast<usize>(group - groups_.Data()));
    queue_.DropGroup(number, true);
}

void RenderTargetDrawing::Protect(const RenderTargetRef& target) noexcept {
    protected_ = IsGroupOpen() ? target : RenderTargetRef{};
}

bool RenderTargetDrawing::IsProtected(const RenderTargetRef& target) const noexcept {
    if (protected_.IsNull() || protected_ != target) {
        return false;
    }

    Log::Warning(LogRenderTargetDrawing,
                 "Render target {Target} can only be read here; the write is refused", target);
    return true;
}

Result<void> RenderTargetDrawing::QueueUpload(const RenderTargetRef& target, uint32 mipLevel,
                                              const graphics::TextureRegion2D& region,
                                              uint64 rowPitch,
                                              render::RenderBlob&& pixels) noexcept {
    RenderTargetDrawQueue::Entry entry;
    entry.kind = RenderTargetDrawQueue::Kind::Upload;
    entry.target = target;
    entry.mipLevel = mipLevel;
    entry.region = region;
    entry.rowPitch = rowPitch;
    entry.pixels = Move(pixels);
    return AddEntry(Move(entry));
}

Result<void> RenderTargetDrawing::QueueRead(const RenderTargetRef& target, uint64 read) noexcept {
    Group* group = FindGroup(openGroup_);
    if (group == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = group->reads.TryEnsureCapacity(group->reads.Size() + 1); !reserved) {
        return reserved;
    }

    RenderTargetDrawQueue::Entry entry;
    entry.kind = RenderTargetDrawQueue::Kind::Read;
    entry.target = target;
    entry.read = read;
    auto added = AddEntry(Move(entry));
    if (added) {
        (void)group->reads.TryPushBack(read);
    }

    return added;
}

void RenderTargetDrawing::NoteGroupError(ErrorCode error) noexcept {
    if (IsGroupOpen()) {
        FailGroup(openGroup_, error);
    }
}

ErrorCode RenderTargetDrawing::GroupError() const noexcept {
    for (const Group& group : groups_) {
        if (group.number == openGroup_) {
            return group.error;
        }
    }

    return ErrorCode::None;
}

RenderTargetDrawing::Group* RenderTargetDrawing::FindGroup(uint64 number) noexcept {
    for (Group& group : groups_) {
        if (group.number == number) {
            return &group;
        }
    }

    return nullptr;
}

void RenderTargetDrawing::FailGroup(uint64 number, ErrorCode error) noexcept {
    Group* group = FindGroup(number);
    if (group != nullptr && group->error == ErrorCode::None) {
        group->error = error;
    }

    // 뒤 요청은 앞의 결과를 읽는다.
    queue_.DropGroup(number, false);
}

void RenderTargetDrawing::DropReads(const Group& group) noexcept {
    for (const uint64 read : group.reads) {
        targets_.CancelRead(read);
    }
}

void RenderTargetDrawing::FinishGroups(uint64 limit) noexcept {
    usize index = 0;
    while (index < groups_.Size() && groups_[index].number < limit) {
        Group& group = groups_[index];
        if (group.number == openGroup_ || queue_.CountGroup(group.number) != 0) {
            ++index;
            continue;
        }

        bool isWaiting = false;
        for (const uint64 read : group.reads) {
            if (group.error != ErrorCode::None) {
                break;
            }

            const Result<void> checked = targets_.CheckRead(read);
            if (!checked && checked.Error() == ErrorCode::NotReady) {
                isWaiting = true;
            } else if (!checked) {
                group.error = checked.Error();
            }
        }

        if (isWaiting && group.error == ErrorCode::None) {
            ++index;
            continue;
        }

        // done이 묶음을 더하거나 연결을 뗄 수 있으므로 먼저 지운다.
        Group ended = Move(group);
        (void)groups_.TryRemoveAt(index);
        if (ended.error != ErrorCode::None) {
            DropReads(ended);
        }

        if (ended.done) {
            ended.done(ended.error == ErrorCode::None ? Result<void>::Success()
                                                      : Result<void>::Failure(ended.error));
            // 앞쪽이 바뀌었을 수 있다. 남은 것은 처음부터 다시 본다.
            index = 0;
        }
    }
}

Result<void> RenderTargetDrawing::RunTransfer(RenderTargetDrawQueue::Entry& entry) noexcept {
    auto opened = OpenTarget(entry.target, entry.kind);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (entry.targetVersion != 0 && entry.targetVersion != opened.Value().version) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry.kind == RenderTargetDrawQueue::Kind::Read) {
        return targets_.PostHeldRead(entry.read);
    }

    if (auto uploaded = targets_.UploadNow(entry.target, entry.mipLevel, entry.region,
                                           entry.rowPitch, Move(entry.pixels));
        !uploaded) {
        return uploaded;
    }

    return targets_.FinishWrite(entry.target, entry.mipLevel == 0 ? RenderTargetMips::Rebuild
                                                                  : RenderTargetMips::UpToDate);
}

bool RenderTargetDrawing::RunTransfers() noexcept {
    bool hasFinished = false;
    while (RenderTargetDrawQueue::Entry* entry = queue_.NextTransfer()) {
        const Result<void> ran = RunTransfer(*entry);
        if (!ran && ran.Error() == ErrorCode::NotReady) {
            break;
        }

        hasFinished = true;
        if (ran) {
            RenderTargetDrawQueue::Complete(*entry);
        } else {
            RenderTargetDrawQueue::Fail(*entry, ran.Error());
            FailGroup(entry->group, ran.Error());
        }
    }

    return hasFinished;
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
    entry.realDeltaTime = time.realDeltaTime;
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

Result<void> RenderTargetDrawing::Prepare(RenderTargetDrawQueue::Entry& entry, FrameArena& arena,
                                          render::RenderTargetDrawRequest& out) noexcept {
    auto opened = OpenTarget(entry.target, entry.kind);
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
    if (entry.kind == RenderTargetDrawQueue::Kind::Clear) {
        // 모든 mip을 지우므로 만들 mip이 없다.
        out.kind = render::RenderTargetDrawKind::Clear;
        out.color = entry.color;
        return Result<void>::Success();
    }

    out.generatesMips = target.autoGenerateMips;
    out.nearestMips = target.mipsFilter == render::MipGenerationFilter::Nearest;
    if (entry.kind == RenderTargetDrawQueue::Kind::Copy) {
        return PrepareCopy(entry, target, out);
    }

    out.time = entry.time;
    out.realTime = entry.realTime;
    out.deltaTime = entry.deltaTime;
    out.realDeltaTime = entry.realDeltaTime;
    if (entry.kind == RenderTargetDrawQueue::Kind::Passes) {
        return PreparePasses(entry, arena, out);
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
    out.material = held->id;
    return Result<void>::Success();
}

Result<void> RenderTargetDrawing::PreparePasses(RenderTargetDrawQueue::Entry& entry,
                                                FrameArena& arena,
                                                render::RenderTargetDrawRequest& out) noexcept {
    // 요청한 뒤에 머티리얼이 다시 저장되어 대상을 읽게 될 수 있다.
    if (entry.passes->ReadsTarget(entry.target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto prepared = entry.passes->Prepare(); !prepared) {
        return prepared;
    }

    auto recorded = entry.passes->Record(arena);
    if (!recorded) {
        return Result<void>::Failure(recorded.Error());
    }

    out.kind = render::RenderTargetDrawKind::Passes;
    out.passes = recorded.Value();
    return Result<void>::Success();
}

Result<void> RenderTargetDrawing::PrepareCopy(RenderTargetDrawQueue::Entry& entry,
                                              const RenderTargetWriteTarget& target,
                                              render::RenderTargetDrawRequest& out) noexcept {
    auto opened = OpenTarget(entry.copySource, RenderTargetDrawQueue::Kind::Copy);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const RenderTargetWriteTarget& source = opened.Value();
    if (entry.copySourceVersion == 0) {
        entry.copySourceVersion = source.version;
    }

    if (entry.copySourceVersion != source.version) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (source.width != target.width || source.height != target.height ||
        source.format != target.format) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.kind = render::RenderTargetDrawKind::Copy;
    out.source = DrawTargetOf(source);
    return Result<void>::Success();
}

Result<void> RenderTargetDrawing::Build(FrameArena& arena,
                                        render::RendererFramePacket& packet) noexcept {
    if (IsGroupOpen()) {
        Log::Fatal(LogRenderTargetDrawing,
                   "A render target group was left open while the frame was built");
    }

    // 앞 BuildFrame이 도중에 실패했으면 Commit 없이 여기로 온다.
    queue_.Commit(false);
    if (connection_ == nullptr || !queue_.CanSend()) {
        return Result<void>::Success();
    }

    const uint32 live = queue_.LiveCount();
    const uint32 capacity =
        live < RenderTargetDrawQueue::PacketCapacity ? live : RenderTargetDrawQueue::PacketCapacity;
    auto requests = arena.TryNewArray<render::RenderTargetDrawRequest>(capacity);
    if (!requests) {
        return Result<void>::Failure(requests.Error());
    }

    usize count = 0;
    bool isBlocked = false;
    // 막힌 뒤에 본 요청의 수다.
    uint32 blockedCount = 0;
    for (RenderTargetDrawQueue::Entry& entry : queue_.Entries()) {
        if (entry.state != RenderTargetDrawQueue::State::Waiting) {
            continue;
        }

        // 올리기와 읽기는 앞선 요청의 결과가 온 뒤에 RunTransfers가 한다. 그 뒤의 요청도 기다린다.
        if (count == capacity || RenderTargetDrawQueue::IsTransfer(entry.kind)) {
            isBlocked = true;
        }

        if (isBlocked) {
            // 다음 packet에 실을 수 없는 요청까지 미리 올리면 맨 앞 요청이나 화면의 텍스처와 예산을
            // 다툰다.
            if (blockedCount == RenderTargetDrawQueue::PacketCapacity) {
                break;
            }

            ++blockedCount;
            // 차례가 왔을 때 처음부터 기다리지 않게 텍스처를 미리 올린다. 머티리얼을 그리지 않는
            // 요청은 null이다.
            connection_->RequireFullTextures(entry.material);
            if (entry.passes) {
                entry.passes->Preload();
            }

            continue;
        }

        render::RenderTargetDrawRequest request;
        if (auto prepared = Prepare(entry, arena, request); !prepared) {
            // 앞 요청이 기다리면 뒤 요청도 기다린다.
            if (prepared.Error() == ErrorCode::NotReady) {
                isBlocked = true;
                continue;
            }

            RenderTargetDrawQueue::Fail(entry, prepared.Error());
            if (entry.group != 0) {
                // 아직 싣지 않은 뒤 요청은 이 결과를 읽는다.
                FailGroup(entry.group, prepared.Error());
            }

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

    if (oldest->kind != RenderTargetDrawQueue::Kind::Material) {
        Log::Warning(LogRenderTargetDrawing,
                     "{Action} render target {Target} has waited {Frames} frames; later draws of "
                     "this world wait too",
                     ActionName(oldest->kind), oldest->target, WaitWarningFrames);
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
    // done이 새로 만든 묶음은 다음 프레임에 끝낸다.
    const uint64 limit = RenderTargetDrawQueue::NextNumber();
    bool mayHaveMore = true;
    while (mayHaveMore) {
        RenderTargetDrawQueue::Entry entry;
        while (queue_.TakeFinished(entry)) {
            Finish(entry, true);
        }

        FinishGroups(limit);
        mayHaveMore = connection_ != nullptr && RunTransfers();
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

    if (entry.kind == RenderTargetDrawQueue::Kind::Material) {
        DropMaterial(entry.material);
    }

    if (entry.group != 0 && error != ErrorCode::None) {
        FailGroup(entry.group, error);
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
    if (entry.kind == RenderTargetDrawQueue::Kind::Copy) {
        (void)targets_.Release(entry.copySource);
    }

    // 쥔 에셋을 연결이 살아 있는 동안 놓는다.
    entry.passes.Reset();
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
    if (entry.kind != RenderTargetDrawQueue::Kind::Material) {
        Log::Error(LogRenderTargetDrawing,
                   "{Action} render target {Target} failed: {Error}; {Hint}",
                   ActionName(entry.kind), entry.target, ErrorCodeName(error),
                   FailureHint(entry.kind, error));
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
