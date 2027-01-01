#include <WorldIntegration/Meshes/MeshRenderCache.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderBufferUpload.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogMeshRenderCache{"WorldIntegration.Meshes"};

const char* MeshKindName(RenderMeshKind kind) noexcept {
    return kind == RenderMeshKind::Skinned ? "Skinned" : "Static";
}

// section마다 그 머티리얼 slot의 UV 밀도를 적는다. slot이 없는 번호는 재지 않은 밀도다.
Result<void> SectionUvDensitiesOf(Span<const uint32> sectionMaterialIndices,
                                  const StructRefArray<MeshMaterialSlot>& slots,
                                  Array<MeshUvDensity>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(sectionMaterialIndices.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 slot : sectionMaterialIndices) {
        (void)out.TryPushBack(slot < slots.Size() ? slots[slot].uvDensity : MeshUvDensity{});
    }

    return Result<void>::Success();
}

// 같은 에셋, 같은 판의 LOD들이 함께 갖는 열쇠다.
render::RenderMeshShapeKey ShapeKeyOf(const AssetId& asset, const ObjectHandle& object) noexcept {
    return {{asset.value.high, asset.value.low},
            {object.registry, (uint64{object.slot} << 32) | object.generation}};
}

} // namespace

const char* MeshRenderStateName(MeshRenderState state) noexcept {
    switch (state) {
    case MeshRenderState::Loading:
        return "Loading";
    case MeshRenderState::Uploading:
        return "Uploading";
    case MeshRenderState::Ready:
        return "Ready";
    case MeshRenderState::Failed:
        return "Failed";
    case MeshRenderState::Empty:
        return "Empty";
    }

    return "Unknown";
}

MeshRenderCache::MeshRenderCache(Allocator& allocator, AssetManager& manager,
                                 render::RenderLane& lane) noexcept
    : allocator_(allocator), manager_(manager), lane_(lane), entries_(allocator),
      handles_(allocator), distanceFieldSources_(allocator) {
}

MeshRenderCache::~MeshRenderCache() noexcept {
    Shutdown();
}

Result<void> MeshRenderCache::Acquire(const RenderMeshKey& key, const AssetLease* held) noexcept {
    const ObjectHandle version = held != nullptr ? held->Object() : ObjectHandle{};
    if (key.IsNull() || key.version != version) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(key)) {
        ++existing->users;
        return Result<void>::Success();
    }

    if (held != nullptr) {
        auto lease = manager_.DuplicateLease(*held);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        Entry entry;
        entry.serial = nextSerial_++;
        entry.users = 1;
        entry.lease = Move(lease.Value());
        auto inserted = entries_.Insert(key, Move(entry));
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    AssetRequest request;
    request.id = key.asset;
    request.expectedType = key.kind == RenderMeshKind::Skinned ? GeneratedType<SkeletalMesh>::Id()
                                                               : GeneratedType<StaticMesh>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    Entry entry;
    entry.serial = nextSerial_++;
    entry.users = 1;
    entry.ticket = Move(ticket.Value());
    const uint64 serial = entry.serial;
    if (auto inserted = entries_.Insert(key, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    Entry* stored = entries_.Find(key);
    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [this, key, serial](Result<AssetLease> lease, const AssetDiagnostic& diagnostic) noexcept {
            OnReady(key, serial, Move(lease), diagnostic.reported);
        });
    if (!callback) {
        (void)entries_.Erase(key);
        return Result<void>::Failure(callback.Error());
    }

    // 등록이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto registered = manager_.OnReady(stored->ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        (void)entries_.Erase(key);
        return registered;
    }

    return Result<void>::Success();
}

Result<void> MeshRenderCache::Release(const RenderMeshKey& key) noexcept {
    Entry* entry = entries_.Find(key);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--entry->users != 0) {
        return Result<void>::Success();
    }

    // handle Retire → lease·티켓 놓기 순서다(RenderBase 6.5절).
    RetireHandle(key, *entry);
    ReleaseSources(*entry);
    (void)entries_.Erase(key);
    return Result<void>::Success();
}

void MeshRenderCache::OnReady(const RenderMeshKey& key, uint64 serial, Result<AssetLease> lease,
                              bool reported) noexcept {
    // Release·Shutdown 뒤 늦게 온 callback은 무시한다.
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(key);
    if (entry == nullptr || entry->serial != serial) {
        return;
    }

    if (!lease) {
        entry->info.state = MeshRenderState::Failed;
        entry->info.error = lease.Error();
        if (reported) {
            Log::Info(LogMeshRenderCache, "{Kind} mesh {Asset} could not be loaded: {Error}",
                      MeshKindName(key.kind), key.asset, ErrorCodeName(lease.Error()));
        } else {
            Log::Warning(LogMeshRenderCache, "{Kind} mesh {Asset} could not be loaded: {Error}",
                         MeshKindName(key.kind), key.asset, ErrorCodeName(lease.Error()));
        }

        return;
    }

    entry->lease = Move(lease.Value());
}

uint32 MeshRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 processed = 0;
    entries_.ForEach([this, &processed](const RenderMeshKey& key, Entry& entry) noexcept {
        if (entry.info.state != MeshRenderState::Loading || !entry.lease.IsValid()) {
            return;
        }

        Upload(key, entry);
        ++processed;
    });
    return processed;
}

void MeshRenderCache::Upload(const RenderMeshKey& key, Entry& entry) noexcept {
    ErrorCode error = ErrorCode::None;
    Array<StreamedBulkRenderStreamSource::Part> distanceFieldParts(allocator_);
    Array<StreamedBulkRenderStreamSource::Part> polyteParts(allocator_);
    // 덩어리를 읽어 기술을 만들고 올린다. extra는 덩어리 뒤에 붙일 구간(skinned morph CSR)이다.
    const auto upload = [&](Span<const uint8> bytes, uint64 totalBytes,
                            const auto& fillExtra) noexcept {
        auto blob = render::RenderBlob::TryAllocate(
            allocator_, static_cast<usize>(render::MeshBufferSize(totalBytes)));
        if (!blob) {
            error = blob.Error();
            return;
        }

        // raw view(36.2절 VC2)는 4 byte 배수라 끝과 정렬 틈을 0으로 채운다.
        uint8* data = blob.Value().MutableView().Data();
        platform::MemoryZero(data, blob.Value().MutableView().Size());
        platform::MemoryCopy(data, bytes.Data(), bytes.Size());
        fillExtra(data);
        if (auto mapped = handles_.Insert(HandleKey(entry.info.buffer), key); !mapped) {
            error = mapped.Error();
            return;
        }

        render::RenderBufferUpload request;
        request.handle = entry.info.buffer;
        request.desc.size = render::MeshBufferSize(totalBytes);
        request.desc.usage = graphics::BufferUsage::Vertex | graphics::BufferUsage::Index |
                             render::MeshBufferReadUsage;
        request.bytes = Move(blob.Value());
        if (auto posted = lane_.PostResource(Move(request), &render::CreateRenderBufferOnLane);
            !posted) {
            error = posted.Error();
            return;
        }

        entry.info.state = MeshRenderState::Uploading;
    };
    const auto reserve = [&]() noexcept {
        auto handle = lane_.ReserveHandle(render::RenderResourceKind::Buffer);
        if (!handle) {
            error = handle.Error();
            return false;
        }

        // 뒤 단계가 실패하면 Fail이 이 handle을 Retire한다.
        entry.info.buffer = handle.Value();
        return true;
    };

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

        if (key.kind == RenderMeshKind::Static) {
            auto resolved = registry.Resolve<StaticMesh>(access, object);
            if (!resolved) {
                error = resolved.Error();
                return;
            }

            auto meshValue = resolved.Value().Get();
            if (!meshValue) {
                error = meshValue.Error();
                return;
            }

            const StaticMesh& asset = *meshValue.Value();
            if (asset.renderData.lods.IsEmpty()) {
                entry.info.state = MeshRenderState::Empty;
                return;
            }

            if (key.lod >= asset.renderData.lods.Size()) {
                error = ErrorCode::CorruptData;
                return;
            }

            const StaticMeshRenderLod& lod = asset.renderData.lods[key.lod];
            auto bytes = packageValue.Value()->BulkBytes(lod.data);
            if (!bytes) {
                error = bytes.Error();
                return;
            }

            if (bytes.Value().Size() != lod.data.rawBytes || bytes.Value().IsEmpty()) {
                error = ErrorCode::CorruptData;
                return;
            }

            if (!entry.staticStreams) {
                auto made = UniquePtr<StaticMeshRenderStreams>::TryMake(allocator_, allocator_);
                if (!made) {
                    error = made.Error();
                    return;
                }

                entry.staticStreams = Move(made.Value());
            }

            if (!reserve()) {
                return;
            }

            if (auto made =
                    MakeStaticMeshRenderDesc(lod, render::RenderBufferRef{entry.info.buffer.slot},
                                             StaticMeshExtendedBounds(asset), *entry.staticStreams);
                !made) {
                error = made.Error();
                return;
            }

            if (auto made = MakeStaticMeshRenderClusters(lod, bytes.Value(), *entry.staticStreams);
                !made) {
                error = made.Error();
                return;
            }

            if (auto made = SectionUvDensitiesOf(entry.staticStreams->sectionMaterialIndices.View(),
                                                 asset.materialSlots,
                                                 entry.staticStreams->sectionUvDensities);
                !made) {
                error = made.Error();
                return;
            }

            if (asset.distanceField.IsPresent()) {
                auto coarsest =
                    packageValue.Value()->BulkBytes(asset.distanceField.mips.Last().data);
                auto storage =
                    UniquePtr<MeshDistanceFieldRenderStorage>::TryMake(allocator_, allocator_);
                if (!coarsest || !storage) {
                    error = !coarsest ? coarsest.Error() : storage.Error();
                    return;
                }

                if (auto made =
                        MakeMeshDistanceFieldRenderDesc(asset.distanceField, coarsest.Value(),
                                                        *storage.Value(), distanceFieldParts);
                    !made) {
                    error = made.Error();
                    return;
                }

                entry.distanceField = Move(storage.Value());
                entry.staticStreams->desc.distanceField = &entry.distanceField->desc;
                entry.staticStreams->desc.shapeKey = ShapeKeyOf(key.asset, object);
            }

            if (asset.distanceField.IsPresent() && asset.cards.IsPresent()) {
                auto storage = UniquePtr<MeshCardsRenderStorage>::TryMake(allocator_, allocator_);
                if (!storage) {
                    error = storage.Error();
                    return;
                }

                if (auto made = MakeMeshCardsRenderDesc(asset.cards, *storage.Value()); !made) {
                    error = made.Error();
                    return;
                }

                entry.cards = Move(storage.Value());
                entry.staticStreams->desc.cards = &entry.cards->desc;
            }

            // Polyte의 섹션 번호는 LOD 0의 것이다. 고정 LOD로 그리는 다른 LOD는 보통 메시다.
            if (key.lod == 0 && asset.polyte.IsPresent()) {
                if (auto made = AttachPolyte(*packageValue.Value(), asset.polyte, entry,
                                             entry.staticStreams->desc, polyteParts);
                    !made) {
                    error = made.Error();
                    return;
                }
            }

            upload(bytes.Value(), lod.data.rawBytes, [](uint8*) noexcept {});
            if (error == ErrorCode::None) {
                entry.info.desc = &entry.staticStreams->desc;
                entry.info.sectionMaterialIndices =
                    entry.staticStreams->sectionMaterialIndices.View();
                entry.info.sectionUvDensities = entry.staticStreams->sectionUvDensities.View();
                // 음수는 에셋 검사가 막는다. 그래도 들어오면 없는 채널로 보아 라이트맵을 끈다.
                entry.info.lightmapTexCoordIndex =
                    static_cast<uint32>(asset.lightMapCoordinateIndex);
                entry.info.lightmapLod = lod.lightmapLod;
            }

            return;
        }

        // skinned(38.5d절 RS12d2): 그 LOD 덩어리 뒤에 morph CSR을 붙인다.
        auto resolved = registry.Resolve<SkeletalMesh>(access, object);
        if (!resolved) {
            error = resolved.Error();
            return;
        }

        auto meshValue = resolved.Value().Get();
        if (!meshValue) {
            error = meshValue.Error();
            return;
        }

        const SkeletalMesh& asset = *meshValue.Value();
        if (asset.renderData.lods.IsEmpty()) {
            entry.info.state = MeshRenderState::Empty;
            return;
        }

        if (key.lod >= asset.renderData.lods.Size()) {
            error = ErrorCode::CorruptData;
            return;
        }

        const SkinnedRenderLod& lod = asset.renderData.lods[key.lod];
        // 데이터가 빈 LOD(장치 없는 프로파일)는 그릴 수 없다(다른 LOD로 조용히 바꾸지 않는다).
        if (lod.vertexCount == 0 || lod.data.rawBytes == 0) {
            error = ErrorCode::CorruptData;
            return;
        }

        auto bytes = packageValue.Value()->BulkBytes(lod.data);
        if (!bytes) {
            error = bytes.Error();
            return;
        }

        if (bytes.Value().Size() != lod.data.rawBytes) {
            error = ErrorCode::CorruptData;
            return;
        }

        SkinnedMorphCsr csr(allocator_);
        if (auto built = BuildSkinnedMorphCsr(lod, bytes.Value(), csr); !built) {
            error = built.Error();
            return;
        }

        const SkinnedMeshUploadLayout layout = SkinnedMeshUploadLayoutOf(lod.data.rawBytes, csr);
        if (!entry.skinnedStreams) {
            auto made = UniquePtr<SkinnedMeshRenderStreams>::TryMake(allocator_, allocator_);
            if (!made) {
                error = made.Error();
                return;
            }

            entry.skinnedStreams = Move(made.Value());
        }

        if (!reserve()) {
            return;
        }

        if (auto made = MakeSkinnedMeshRenderDesc(
                lod, render::RenderBufferRef{entry.info.buffer.slot}, layout,
                SkeletalMeshExtendedBounds(asset), *entry.skinnedStreams);
            !made) {
            error = made.Error();
            return;
        }

        if (auto cloth = MakeSkinnedClothRenderSections(
                lod, bytes.Value(), render::RenderBufferRef{entry.info.buffer.slot},
                *entry.skinnedStreams);
            !cloth) {
            error = cloth.Error();
            return;
        }

        if (auto made =
                SectionUvDensitiesOf(entry.skinnedStreams->sectionMaterialIndices.View(),
                                     asset.materialSlots, entry.skinnedStreams->sectionUvDensities);
            !made) {
            error = made.Error();
            return;
        }

        // 스킨 메시의 Polyte는 LOD 0의 본 차례를 쓴다(Docs/Design/Polyte 8.1절). 다른 LOD는 보통
        // 경로로 그린다.
        if (key.lod == 0 && asset.polyte.IsPresent()) {
            if (auto made = AttachPolyte(*packageValue.Value(), asset.polyte, entry,
                                         entry.skinnedStreams->desc, polyteParts);
                !made) {
                error = made.Error();
                return;
            }
        }

        upload(bytes.Value(), layout.totalBytes, [&](uint8* data) noexcept {
            if (csr.offsets.IsEmpty()) {
                return;
            }

            platform::MemoryCopy(data + layout.offsetsByte, csr.offsets.Data(),
                                 csr.offsets.Size() * sizeof(uint32));
            platform::MemoryCopy(data + layout.entriesByte, csr.entries.Data(),
                                 csr.entries.Size() * sizeof(uint32));
        });
        if (error == ErrorCode::None) {
            entry.info.desc = &entry.skinnedStreams->desc;
            entry.info.sectionMaterialIndices = entry.skinnedStreams->sectionMaterialIndices.View();
            entry.info.sectionUvDensities = entry.skinnedStreams->sectionUvDensities.View();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        Fail(key, entry, error);
        return;
    }

    // 소스는 manager.With 밖에서 연다.
    if (!distanceFieldParts.IsEmpty()) {
        OpenDistanceFieldSource(key, entry, distanceFieldParts.View());
    }

    if (!polyteParts.IsEmpty()) {
        OpenPolyteSource(key, entry, polyteParts.View());
    }
}

void MeshRenderCache::OpenDistanceFieldSource(
    const RenderMeshKey& key, Entry& entry,
    Span<const StreamedBulkRenderStreamSource::Part> parts) noexcept {
    const ObjectHandle object = entry.lease.Object();
    ErrorCode error = ErrorCode::None;
    auto shared = distanceFieldSources_.FindOrAdd(object);
    if (!shared) {
        error = shared.Error();
    } else {
        DistanceFieldSource& field = *shared.Value().value;
        if (field.users == 0) {
            auto source =
                StreamedBulkRenderStreamSource::Create(allocator_, manager_, entry.lease, parts);
            field.source = source ? source.Value() : nullptr;
            error = source ? ErrorCode::None : source.Error();
        }

        ++field.users;
        entry.distanceFieldObject = object;
        entry.distanceFieldSource = field.source;
        entry.distanceField->desc.source = field.source;
    }

    if (entry.distanceFieldSource == nullptr) {
        KeepCoarsestDistanceFieldMip(*entry.distanceField);
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogMeshRenderCache,
                     "The distance field of static mesh {Asset} cannot be streamed ({Error}); only "
                     "its coarsest mip is used",
                     key.asset, ErrorCodeName(error));
    }
}

Result<void>
MeshRenderCache::AttachPolyte(const Package& package, const MeshPolyte& polyte, Entry& entry,
                              render::RenderMeshDesc& desc,
                              Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept {
    auto storage = UniquePtr<MeshPolyteRenderStorage>::TryMake(allocator_, allocator_);
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    auto tables = package.BulkBytes(polyte.tables);
    if (!tables) {
        return Result<void>::Failure(tables.Error());
    }

    if (polyte.rootPageCount > polyte.pages.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<Span<const uint8>> roots(allocator_);
    for (uint32 page = 0; page < polyte.rootPageCount; ++page) {
        auto root = package.BulkBytes(polyte.pages[page]);
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (auto pushed = roots.TryPushBack(root.Value()); !pushed) {
            return pushed;
        }
    }

    if (auto made =
            MakeMeshPolyteRenderDesc(polyte, tables.Value(), roots.View(), *storage.Value(), parts);
        !made) {
        return made;
    }

    entry.polyte = Move(storage.Value());
    desc.polyte = &entry.polyte->desc;
    return Result<void>::Success();
}

void MeshRenderCache::OpenPolyteSource(
    const RenderMeshKey& key, Entry& entry,
    Span<const StreamedBulkRenderStreamSource::Part> parts) noexcept {
    auto source = StreamedBulkRenderStreamSource::Create(allocator_, manager_, entry.lease, parts);
    if (!source) {
        render::RenderMeshDesc& desc = key.kind == RenderMeshKind::Skinned
                                           ? entry.skinnedStreams->desc
                                           : entry.staticStreams->desc;
        desc.polyte = nullptr;
        entry.polyte.Reset();
        Log::Warning(LogMeshRenderCache,
                     "The Polyte pages of mesh {Asset} cannot be streamed ({Error}); it is drawn "
                     "with its regular mesh",
                     key.asset, ErrorCodeName(source.Error()));
        return;
    }

    entry.polyteSource = source.Value();
    entry.polyte->desc.source = source.Value();
}

void MeshRenderCache::ReleaseSources(Entry& entry) noexcept {
    const auto close = [](StreamedBulkRenderStreamSource* source) noexcept {
        if (source != nullptr) {
            source->Detach();
            source->Drop();
        }
    };
    close(entry.polyteSource);
    entry.polyteSource = nullptr;
    entry.distanceFieldSource = nullptr;
    DistanceFieldSource* const field = entry.distanceFieldObject.IsNull()
                                           ? nullptr
                                           : distanceFieldSources_.Find(entry.distanceFieldObject);
    if (field != nullptr && --field->users == 0) {
        close(field->source);
        (void)distanceFieldSources_.Erase(entry.distanceFieldObject);
    }

    entry.distanceFieldObject = {};
}

void MeshRenderCache::NoteAddSent(const RenderMeshKey& key) noexcept {
    const Entry* entry = entries_.Find(key);
    if (entry == nullptr) {
        return;
    }

    if (entry->distanceFieldSource != nullptr) {
        entry->distanceFieldSource->Retain();
    }

    if (entry->polyteSource != nullptr) {
        entry->polyteSource->Retain();
    }
}

void MeshRenderCache::NoteAddUnsent(const RenderMeshKey& key) noexcept {
    const Entry* entry = entries_.Find(key);
    if (entry == nullptr) {
        return;
    }

    if (entry->distanceFieldSource != nullptr) {
        entry->distanceFieldSource->Drop();
    }

    if (entry->polyteSource != nullptr) {
        entry->polyteSource->Drop();
    }
}

const StreamedBulkRenderStreamSource*
MeshRenderCache::DistanceFieldSourceOf(const RenderMeshKey& key) const noexcept {
    const Entry* entry = entries_.Find(key);
    return entry != nullptr ? entry->distanceFieldSource : nullptr;
}

const StreamedBulkRenderStreamSource*
MeshRenderCache::PolyteSourceOf(const RenderMeshKey& key) const noexcept {
    const Entry* entry = entries_.Find(key);
    return entry != nullptr ? entry->polyteSource : nullptr;
}

void MeshRenderCache::Fail(const RenderMeshKey& key, Entry& entry, ErrorCode error) noexcept {
    RetireHandle(key, entry);
    entry.info.state = MeshRenderState::Failed;
    entry.info.error = error;
    entry.info.desc = nullptr;
    entry.info.sectionMaterialIndices = {};
    entry.info.sectionUvDensities = {};
    Log::Warning(LogMeshRenderCache, "{Kind} mesh {Asset} LOD {Lod} could not be uploaded: {Error}",
                 MeshKindName(key.kind), key.asset, key.lod, ErrorCodeName(error));
}

void MeshRenderCache::RetireHandle(const RenderMeshKey& key, Entry& entry) noexcept {
    if (entry.info.buffer.IsNull()) {
        return;
    }

    (void)handles_.Erase(HandleKey(entry.info.buffer));
    if (auto retired = lane_.Retire(entry.info.buffer); !retired) {
        Log::Warning(LogMeshRenderCache,
                     "{Kind} mesh {Asset} buffer handle could not be retired: {Error}",
                     MeshKindName(key.kind), key.asset, ErrorCodeName(retired.Error()));
    }

    entry.info.buffer = render::RenderHandle{};
}

uint32 MeshRenderCache::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    uint32 changed = 0;
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ResourceReady &&
            notice.kind != render::RenderNoticeKind::ResourceFailed) {
            continue;
        }

        const RenderMeshKey* key = handles_.Find(HandleKey(notice.handle));
        Entry* entry = key != nullptr ? entries_.Find(*key) : nullptr;
        if (entry == nullptr || !(entry->info.buffer == notice.handle) ||
            entry->info.state != MeshRenderState::Uploading) {
            continue;
        }

        ++changed;
        if (notice.kind == render::RenderNoticeKind::ResourceReady) {
            entry->info.state = MeshRenderState::Ready;
            continue;
        }

        // handle은 그대로 둔다(렌더러는 Failed 버퍼의 그리기를 건너뛴다 — 마지막 Release가
        // Retire한다).
        entry->info.state = MeshRenderState::Failed;
        entry->info.error = notice.error;
        Log::Warning(LogMeshRenderCache,
                     "{Kind} mesh {Asset} device buffer could not be created: {Error}",
                     MeshKindName(key->kind), key->asset, ErrorCodeName(notice.error));
    }

    return changed;
}

bool MeshRenderCache::Find(const RenderMeshKey& key, MeshRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(key);
    if (entry == nullptr) {
        return false;
    }

    out = entry->info;
    return true;
}

void MeshRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    entries_.ForEach([this](const RenderMeshKey& key, Entry& entry) noexcept {
        RetireHandle(key, entry);
        ReleaseSources(entry);
    });
    entries_.Clear();
    handles_.Clear();
}

uint32 MeshRenderCache::CountIn(MeshRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([state, &count](const RenderMeshKey&, const Entry& entry) noexcept {
        count += entry.info.state == state ? 1u : 0u;
    });
    return count;
}

uint32 MeshRenderCache::UsersOf(const RenderMeshKey& key) const noexcept {
    const Entry* entry = entries_.Find(key);
    return entry != nullptr ? entry->users : 0u;
}

} // namespace rocks
