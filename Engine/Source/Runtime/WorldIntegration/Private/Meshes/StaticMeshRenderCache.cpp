#include <WorldIntegration/Meshes/StaticMeshRenderCache.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderBufferUpload.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogStaticMeshRenderCache{"WorldIntegration.Meshes"};

} // namespace

const char* StaticMeshRenderStateName(StaticMeshRenderState state) noexcept {
    switch (state) {
    case StaticMeshRenderState::Loading:
        return "Loading";
    case StaticMeshRenderState::Uploading:
        return "Uploading";
    case StaticMeshRenderState::Ready:
        return "Ready";
    case StaticMeshRenderState::Failed:
        return "Failed";
    }

    return "Unknown";
}

StaticMeshRenderCache::StaticMeshRenderCache(Allocator& allocator, AssetManager& manager,
                                             render::RenderLane& lane) noexcept
    : allocator_(allocator), manager_(manager), lane_(lane), entries_(allocator),
      handles_(allocator) {
}

StaticMeshRenderCache::~StaticMeshRenderCache() noexcept {
    Shutdown();
}

Result<void> StaticMeshRenderCache::Acquire(AssetId mesh) noexcept {
    if (mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(mesh)) {
        ++existing->users;
        return Result<void>::Success();
    }

    AssetRequest request;
    request.id = mesh;
    request.expectedType = GeneratedType<StaticMesh>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    Entry entry;
    entry.serial = nextSerial_++;
    entry.users = 1;
    entry.ticket = Move(ticket.Value());
    const uint64 serial = entry.serial;
    if (auto inserted = entries_.Insert(mesh, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    Entry* stored = entries_.Find(mesh);
    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [this, mesh, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            OnReady(mesh, serial, Move(lease));
        });
    if (!callback) {
        (void)entries_.Erase(mesh);
        return Result<void>::Failure(callback.Error());
    }

    // 등록이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto registered = manager_.OnReady(stored->ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        (void)entries_.Erase(mesh);
        return registered;
    }

    return Result<void>::Success();
}

Result<void> StaticMeshRenderCache::Release(AssetId mesh) noexcept {
    Entry* entry = entries_.Find(mesh);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--entry->users != 0) {
        return Result<void>::Success();
    }

    // handle Retire → lease·티켓 놓기 순서다(RenderBase 6.5절).
    RetireHandle(mesh, *entry);
    (void)entries_.Erase(mesh);
    return Result<void>::Success();
}

void StaticMeshRenderCache::OnReady(AssetId mesh, uint64 serial,
                                    Result<AssetLease> lease) noexcept {
    // Release·Shutdown 뒤 늦게 온 callback은 무시한다.
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(mesh);
    if (entry == nullptr || entry->serial != serial) {
        return;
    }

    if (!lease) {
        entry->info.state = StaticMeshRenderState::Failed;
        entry->info.error = lease.Error();
        Log::Warning(LogStaticMeshRenderCache, "Static mesh {Asset} could not be loaded: {Error}",
                     mesh, ErrorCodeName(lease.Error()));
        return;
    }

    entry->lease = Move(lease.Value());
}

uint32 StaticMeshRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 processed = 0;
    entries_.ForEach([this, &processed](const AssetId& mesh, Entry& entry) noexcept {
        if (entry.info.state != StaticMeshRenderState::Loading || !entry.lease.IsValid()) {
            return;
        }

        Upload(mesh, entry);
        ++processed;
    });
    return processed;
}

void StaticMeshRenderCache::Upload(AssetId mesh, Entry& entry) noexcept {
    ErrorCode error = ErrorCode::None;
    auto opened = manager_.With(entry.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto resolved = registry.Resolve<StaticMesh>(access, object);
        auto package = registry.Resolve<Package>(access, entry.lease.Package());
        if (!resolved || !package) {
            error = !resolved ? resolved.Error() : package.Error();
            return;
        }

        auto meshValue = resolved.Value().Get();
        auto packageValue = package.Value().Get();
        if (!meshValue || !packageValue) {
            error = !meshValue ? meshValue.Error() : packageValue.Error();
            return;
        }

        const StaticMesh& asset = *meshValue.Value();
        if (asset.renderData.lods.IsEmpty()) {
            error = ErrorCode::CorruptData;
            return;
        }

        const StaticMeshRenderLod& lod = asset.renderData.lods[0];
        auto bytes = packageValue.Value()->BulkBytes(lod.data);
        if (!bytes) {
            error = bytes.Error();
            return;
        }

        if (bytes.Value().Size() != lod.data.rawBytes || bytes.Value().IsEmpty()) {
            error = ErrorCode::CorruptData;
            return;
        }

        if (!entry.streams) {
            auto made = UniquePtr<StaticMeshRenderStreams>::TryMake(allocator_, allocator_);
            if (!made) {
                error = made.Error();
                return;
            }

            entry.streams = Move(made.Value());
        }

        auto handle = lane_.ReserveHandle(render::RenderResourceKind::Buffer);
        if (!handle) {
            error = handle.Error();
            return;
        }

        // 뒤 단계가 실패하면 Fail이 이 handle을 Retire한다.
        entry.info.buffer = handle.Value();
        if (auto made = MakeStaticMeshRenderDesc(lod, render::RenderBufferRef{handle.Value().slot},
                                                 StaticMeshExtendedBounds(asset), *entry.streams);
            !made) {
            error = made.Error();
            return;
        }

        // raw view(36.2절 VC2)는 4 byte 배수라 끝을 0으로 채운다.
        auto blob = render::RenderBlob::TryAllocate(
            allocator_, static_cast<usize>(render::MeshBufferSize(lod.data.rawBytes)));
        if (!blob) {
            error = blob.Error();
            return;
        }

        platform::MemoryCopy(blob.Value().MutableView().Data(), bytes.Value().Data(),
                             bytes.Value().Size());

        if (auto mapped = handles_.Insert(HandleKey(handle.Value()), mesh); !mapped) {
            error = mapped.Error();
            return;
        }

        render::RenderBufferUpload upload;
        upload.handle = handle.Value();
        upload.desc.size = render::MeshBufferSize(lod.data.rawBytes);
        upload.desc.usage = graphics::BufferUsage::Vertex | graphics::BufferUsage::Index |
                            render::MeshBufferReadUsage;
        upload.bytes = Move(blob.Value());
        if (auto posted = lane_.PostResource(Move(upload), &render::CreateRenderBufferOnLane);
            !posted) {
            error = posted.Error();
            return;
        }

        entry.info.state = StaticMeshRenderState::Uploading;
        entry.info.desc = &entry.streams->desc;
        entry.info.sectionMaterialIndices = entry.streams->sectionMaterialIndices.View();
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        Fail(mesh, entry, error);
    }
}

void StaticMeshRenderCache::Fail(AssetId mesh, Entry& entry, ErrorCode error) noexcept {
    RetireHandle(mesh, entry);
    entry.info.state = StaticMeshRenderState::Failed;
    entry.info.error = error;
    entry.info.desc = nullptr;
    entry.info.sectionMaterialIndices = {};
    Log::Warning(LogStaticMeshRenderCache, "Static mesh {Asset} could not be uploaded: {Error}",
                 mesh, ErrorCodeName(error));
}

void StaticMeshRenderCache::RetireHandle(AssetId mesh, Entry& entry) noexcept {
    if (entry.info.buffer.IsNull()) {
        return;
    }

    (void)handles_.Erase(HandleKey(entry.info.buffer));
    if (auto retired = lane_.Retire(entry.info.buffer); !retired) {
        Log::Warning(LogStaticMeshRenderCache,
                     "Static mesh {Asset} buffer handle could not be retired: {Error}", mesh,
                     ErrorCodeName(retired.Error()));
    }

    entry.info.buffer = render::RenderHandle{};
}

uint32 StaticMeshRenderCache::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    uint32 changed = 0;
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ResourceReady &&
            notice.kind != render::RenderNoticeKind::ResourceFailed) {
            continue;
        }

        const AssetId* mesh = handles_.Find(HandleKey(notice.handle));
        Entry* entry = mesh != nullptr ? entries_.Find(*mesh) : nullptr;
        if (entry == nullptr || !(entry->info.buffer == notice.handle) ||
            entry->info.state != StaticMeshRenderState::Uploading) {
            continue;
        }

        ++changed;
        if (notice.kind == render::RenderNoticeKind::ResourceReady) {
            entry->info.state = StaticMeshRenderState::Ready;
            continue;
        }

        // handle은 그대로 둔다(렌더러는 Failed 버퍼의 그리기를 건너뛴다 — 마지막 Release가
        // Retire한다).
        entry->info.state = StaticMeshRenderState::Failed;
        entry->info.error = notice.error;
        Log::Warning(LogStaticMeshRenderCache,
                     "Static mesh {Asset} device buffer could not be created: {Error}", *mesh,
                     ErrorCodeName(notice.error));
    }

    return changed;
}

bool StaticMeshRenderCache::Find(AssetId mesh, StaticMeshRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(mesh);
    if (entry == nullptr) {
        return false;
    }

    out = entry->info;
    return true;
}

void StaticMeshRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    entries_.ForEach(
        [this](const AssetId& mesh, Entry& entry) noexcept { RetireHandle(mesh, entry); });
    entries_.Clear();
    handles_.Clear();
}

uint32 StaticMeshRenderCache::CountIn(StaticMeshRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([state, &count](const AssetId&, const Entry& entry) noexcept {
        count += entry.info.state == state ? 1u : 0u;
    });
    return count;
}

uint32 StaticMeshRenderCache::UsersOf(AssetId mesh) const noexcept {
    const Entry* entry = entries_.Find(mesh);
    return entry != nullptr ? entry->users : 0u;
}

} // namespace rocks
