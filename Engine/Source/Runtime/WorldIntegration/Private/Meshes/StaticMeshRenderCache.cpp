#include <WorldIntegration/Meshes/StaticMeshRenderCache.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Platform/Memory.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/RenderBufferUpload.h>

namespace rocks {

struct CpuSkinMesh {
    MeshRenderStream positions;
    MeshRenderStream basis;
    MeshRenderStream boneIndices;
    MeshRenderStream boneWeights;
    render::RenderBlob rest;
    Array<SkinningMatrix> previous;
    uint32 vertexCount = 0;
    uint32 boneCount = 0;
    uint32 influences = 0;
    bool wideIndices = false;
    bool wideWeights = false;

    explicit CpuSkinMesh(Allocator& allocator) noexcept : previous(allocator) {
    }
};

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

Result<void> StaticMeshRenderCache::Acquire(AssetId mesh, AssetId skinnedSource) noexcept {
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
    const bool skinned = !skinnedSource.IsNull();
    request.id = skinned ? skinnedSource : mesh;
    request.expectedType =
        skinned ? GeneratedType<SkeletalMesh>::Id() : GeneratedType<StaticMesh>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    Entry entry;
    entry.skinned = skinned;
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
        auto package = registry.Resolve<Package>(access, entry.lease.Package());
        if (!package) {
            error = package.Error();
            return;
        }

        auto packageValue = package.Value().Get();
        if (!packageValue) {
            error = packageValue.Error();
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
        const render::RenderBufferRef buffer{handle.Value().slot};
        auto blob = [&]() -> Result<render::RenderBlob> {
            if (entry.skinned) {
                auto asset = registry.Resolve<SkeletalMesh>(access, object);
                if (!asset) {
                    return Result<render::RenderBlob>::Failure(asset.Error());
                }

                auto value = asset.Value().Get();
                if (!value) {
                    return Result<render::RenderBlob>::Failure(value.Error());
                }

                const auto& skeletal = *value.Value();
                if (skeletal.renderData.lods.IsEmpty()) {
                    return Result<render::RenderBlob>::Failure(ErrorCode::CorruptData);
                }

                const auto& lod = skeletal.renderData.lods[0];
                auto bytes = packageValue.Value()->BulkBytes(lod.data);
                if (!bytes) {
                    return Result<render::RenderBlob>::Failure(bytes.Error());
                }

                auto valid = ValidateSkeletalMeshRenderData(skeletal.renderData,
                                                            skeletal.bones.bones.Size());
                if (valid) {
                    valid = ValidateSkinnedRenderLodBulk(lod, 0, bytes.Value());
                }

                if (valid) {
                    valid = MakeSkinnedMeshRenderDesc(
                        lod, buffer, SkeletalMeshExtendedBounds(skeletal), *entry.streams);
                }

                if (!valid) {
                    return Result<render::RenderBlob>::Failure(valid.Error());
                }

                auto skin = UniquePtr<CpuSkinMesh>::TryMake(allocator_, allocator_);
                auto rest = render::RenderBlob::TryCopy(allocator_, bytes.Value());
                if (!skin || !rest) {
                    return Result<render::RenderBlob>::Failure(!skin ? skin.Error() : rest.Error());
                }

                entry.skin = Move(skin.Value());
                entry.skin->rest = Move(rest.Value());
                entry.skin->positions = lod.positions;
                entry.skin->basis = lod.tangentBasis;
                entry.skin->boneIndices = lod.boneIndices;
                entry.skin->boneWeights = lod.boneWeights;
                entry.skin->vertexCount = lod.vertexCount;
                entry.skin->boneCount = static_cast<uint32>(lod.boneMap.Size());
                entry.skin->influences = lod.influencesPerVertex;
                entry.skin->wideIndices = lod.boneIndices.vertexFormat ==
                                          static_cast<uint32>(graphics::VertexFormat::UShort4);
                entry.skin->wideWeights = lod.boneWeights.vertexFormat ==
                                          static_cast<uint32>(graphics::VertexFormat::UShort4Unorm);
                return render::RenderBlob::TryCopy(allocator_, bytes.Value());
            }

            auto asset = registry.Resolve<StaticMesh>(access, object);
            if (!asset) {
                return Result<render::RenderBlob>::Failure(asset.Error());
            }

            auto value = asset.Value().Get();
            if (!value) {
                return Result<render::RenderBlob>::Failure(value.Error());
            }

            const auto& mesh = *value.Value();
            if (mesh.renderData.lods.IsEmpty()) {
                return Result<render::RenderBlob>::Failure(ErrorCode::CorruptData);
            }

            const auto& lod = mesh.renderData.lods[0];
            auto bytes = packageValue.Value()->BulkBytes(lod.data);
            if (!bytes) {
                return Result<render::RenderBlob>::Failure(bytes.Error());
            }

            if (bytes.Value().Size() != lod.data.rawBytes || bytes.Value().IsEmpty()) {
                return Result<render::RenderBlob>::Failure(ErrorCode::CorruptData);
            }

            if (auto made = MakeStaticMeshRenderDesc(lod, buffer, StaticMeshExtendedBounds(mesh),
                                                     *entry.streams);
                !made) {
                return Result<render::RenderBlob>::Failure(made.Error());
            }

            return render::RenderBlob::TryCopy(allocator_, bytes.Value());
        }();
        if (!blob) {
            error = blob.Error();
            return;
        }

        if (auto mapped = handles_.Insert(HandleKey(handle.Value()), mesh); !mapped) {
            error = mapped.Error();
            return;
        }

        render::RenderBufferUpload upload;
        upload.handle = handle.Value();
        upload.desc.size = blob.Value().Size();
        upload.desc.usage = graphics::BufferUsage::Vertex | graphics::BufferUsage::Index;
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

Result<void> StaticMeshRenderCache::UpdateSkin(AssetId instance,
                                               Span<const SkinningMatrix> pose) noexcept {
    Entry* entry = entries_.Find(instance);
    if (entry == nullptr || !entry->skin || entry->info.state != StaticMeshRenderState::Ready) {
        return Result<void>::Success();
    }

    auto& skin = *entry->skin;
    if (pose.Size() != skin.boneCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (skin.previous.Size() == pose.Size() &&
        platform::MemoryEquals(skin.previous.Data(), pose.Data(),
                               pose.Size() * sizeof(SkinningMatrix))) {
        return Result<void>::Success();
    }

    const usize begin = static_cast<usize>(math::Min(skin.positions.offset, skin.basis.offset));
    const usize end = static_cast<usize>(math::Max(skin.positions.offset + skin.positions.byteSize,
                                                   skin.basis.offset + skin.basis.byteSize));
    const auto rest = skin.rest.View();
    auto update = render::RenderBlob::TryCopy(allocator_, {rest.Data() + begin, end - begin});
    if (!update) {
        return Result<void>::Failure(update.Error());
    }

    auto previous = skin.previous.TryEnsureCapacity(pose.Size());
    if (!previous) {
        return previous;
    }

    auto readLane = [&](const MeshRenderStream& stream, usize lane, bool wide) -> uint32 {
        const uint8* source = rest.Data() + stream.offset;
        return wide ? static_cast<uint32>(source[lane * 2]) |
                          (static_cast<uint32>(source[lane * 2 + 1]) << 8)
                    : source[lane];
    };
    const bool wideBasis =
        skin.basis.vertexFormat == static_cast<uint32>(graphics::VertexFormat::Short4Snorm);
    const usize basisElement = wideBasis ? 8 : 4;
    const float weightTotal = skin.wideWeights ? 65535.0f : 255.0f;

    for (uint32 vertex = 0; vertex < skin.vertexCount; ++vertex) {
        const usize posOffset =
            static_cast<usize>(skin.positions.offset) + vertex * sizeof(float) * 3;
        const usize basisOffset = static_cast<usize>(skin.basis.offset) + vertex * basisElement * 2;
        float position[3];
        platform::MemoryCopy(position, rest.Data() + posOffset, sizeof(position));

        SkinningMatrix blended{};
        for (uint32 i = 0; i < skin.influences; ++i) {
            const usize lane = static_cast<usize>(vertex) * skin.influences + i;
            const float weight =
                static_cast<float>(readLane(skin.boneWeights, lane, skin.wideWeights)) /
                weightTotal;
            const auto& joint = pose[readLane(skin.boneIndices, lane, skin.wideIndices)];
            for (uint32 column = 0; column < 3; ++column) {
                for (uint32 row = 0; row < 4; ++row) {
                    blended.columns[column][row] += weight * joint.columns[column][row];
                }
            }
        }

        auto transform = [&](const float (&source)[3], float w, float (&target)[3]) {
            for (uint32 column = 0; column < 3; ++column) {
                const auto& c = blended.columns[column];
                target[column] = source[0] * c[0] + source[1] * c[1] + source[2] * c[2] + w * c[3];
            }
        };
        uint8* target = update.Value().MutableView().Data();
        float deformed[3];
        transform(position, 1.0f, deformed);
        platform::MemoryCopy(target + posOffset - begin, deformed, sizeof(deformed));

        auto writeDirection = [&]<class Packed>(usize offset, float limit) {
            Packed packed[4];
            platform::MemoryCopy(packed, rest.Data() + offset, sizeof(packed));
            const float direction[] = {static_cast<float>(packed[0]), static_cast<float>(packed[1]),
                                       static_cast<float>(packed[2])};
            transform(direction, 0.0f, deformed);
            if (auto normalized = Vec3(deformed[0], deformed[1], deformed[2]).TryNormalize()) {
                const auto& v = normalized.Value();
                packed[0] = static_cast<Packed>(math::Round(v.x * limit));
                packed[1] = static_cast<Packed>(math::Round(v.y * limit));
                packed[2] = static_cast<Packed>(math::Round(v.z * limit));
            }

            platform::MemoryCopy(target + offset - begin, packed, sizeof(packed));
        };
        for (usize item = 0; item < 2; ++item) {
            const usize offset = basisOffset + item * basisElement;
            if (wideBasis) {
                writeDirection.operator()<int16>(offset, 32767.0f);
            } else {
                writeDirection.operator()<int8>(offset, 127.0f);
            }
        }
    }

    auto posted = lane_.UpdateBuffer(entry->info.buffer, begin, Move(update.Value()));
    if (posted) {
        skin.previous.Clear();
        (void)skin.previous.TryAppend(pose);
    }

    return posted;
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
