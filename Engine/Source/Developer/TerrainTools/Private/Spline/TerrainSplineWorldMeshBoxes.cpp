// World의 에셋에서 읽는 spline 메시의 상자(Docs/Design/Terrain 8.13.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Function.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Task/TaskLane.h>
#include <TerrainTools/Spline/TerrainSplineWorldMeshBoxes.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks {

namespace {

bool SplineBoxListed(Span<const AssetId> packages, const AssetId& asset) noexcept {
    for (const AssetId& package : packages) {
        if (package == asset) {
            return true;
        }
    }

    return packages.IsEmpty();
}

} // namespace

TerrainSplineWorldMeshBoxes::TerrainSplineWorldMeshBoxes(World& world) noexcept : world_(world) {
}

TerrainSplineWorldMeshBoxes::~TerrainSplineWorldMeshBoxes() {
    if (inbox_) {
        inbox_->owner = nullptr;
    }
}

Result<ComponentBounds>
TerrainSplineWorldMeshBoxes::Find(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Out = Result<ComponentBounds>;
    auto* loader = world_.GetSubsystem<ComponentAssetLoader>();
    AssetManager* const manager = loader != nullptr ? loader->Manager() : nullptr;
    Entry* entry = FindEntry(mesh.asset);
    if (entry == nullptr) {
        Entry added;
        added.asset = mesh.asset;
        if (auto pushed = entries_.TryPushBack(Move(added)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        entry = &entries_.Last();
        if (manager != nullptr) {
            Start(*manager, *entry);
        } else {
            // 물은 메시로 적어 두어야 그 패키지가 바뀌었을 때 다시 묻게 한다.
            Fail(*entry, ErrorCode::DependencyFailed);
        }
    } else if (entry->state == State::Loading && manager != nullptr) {
        (void)Wait(*manager, *entry);
    }

    switch (entry->state) {
    case State::Loading:
        return Out::Failure(ErrorCode::NotReady);
    case State::Failed:
        return Out::Failure(entry->error);
    case State::Ready:
        break;
    }

    return Out::Success(entry->bounds);
}

bool TerrainSplineWorldMeshBoxes::PackagesChanged(Span<const AssetId> packages) noexcept {
    bool isDropped = false;
    for (usize index = entries_.Size(); index > 0; --index) {
        if (SplineBoxListed(packages, entries_[index - 1].asset)) {
            (void)entries_.TryRemoveAtSwap(index - 1);
            isDropped = true;
        }
    }

    return isDropped;
}

void TerrainSplineWorldMeshBoxes::Retry() noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1].state == State::Failed) {
            (void)entries_.TryRemoveAtSwap(index - 1);
        }
    }
}

TerrainSplineWorldMeshBoxes::Entry*
TerrainSplineWorldMeshBoxes::FindEntry(const AssetId& asset) noexcept {
    for (Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

void TerrainSplineWorldMeshBoxes::Start(AssetManager& manager, Entry& entry) noexcept {
    // 레벨의 메시 컴포넌트가 쓰는 것은 대개 이미 상주한다.
    if (auto resident = manager.AcquireResidentLease(entry.asset); resident) {
        Read(manager, resident.Value(), entry);
        return;
    }

    if (Wait(manager, entry)) {
        return;
    }

    if (auto requested = Request(manager, entry); !requested) {
        Fail(entry, requested.Error());
    }
}

Result<void> TerrainSplineWorldMeshBoxes::Request(AssetManager& manager, Entry& entry) noexcept {
    if (!inbox_) {
        auto made = SharedPtr<Inbox>::TryMake(TerrainAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        inbox_ = Move(made.Value());
        inbox_->owner = this;
    }

    AssetRequest request;
    request.id = entry.asset;
    request.expectedType = GeneratedType<StaticMesh>::Id();
    auto ticket = manager.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    entry.request = ++nextRequest_;
    auto callback = AssetReadyCallback::TryCreate(
        TerrainAllocator(), [inbox = inbox_, asset = entry.asset, request = entry.request](
                                Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (inbox->owner != nullptr) {
                inbox->owner->OnReady(asset, request, Move(lease));
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto registered = manager.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
        !registered) {
        return registered;
    }

    entry.ticket = Move(ticket.Value());
    return Result<void>::Success();
}

bool TerrainSplineWorldMeshBoxes::Wait(AssetManager& manager, Entry& entry) noexcept {
    if (!isBlocking_ || !manager.CheckBlocking()) {
        return false;
    }

    // 번호를 지워 기다리는 동안 온 앞 요청의 callback을 거른다.
    entry.request = 0;
    entry.ticket = LoadTicket();
    AssetRequest request;
    request.id = entry.asset;
    request.expectedType = GeneratedType<StaticMesh>::Id();
    auto lease = manager.LoadBlocking(request, "TerrainSplineWorldMeshBoxes");
    if (lease) {
        Read(manager, lease.Value(), entry);
    } else {
        Fail(entry, lease.Error());
    }

    return true;
}

void TerrainSplineWorldMeshBoxes::OnReady(const AssetId& asset, uint64 request,
                                          Result<AssetLease> lease) noexcept {
    Entry* const entry = FindEntry(asset);
    if (entry == nullptr || entry->state != State::Loading || entry->request != request) {
        return;
    }

    entry->ticket = LoadTicket();
    auto* loader = world_.GetSubsystem<ComponentAssetLoader>();
    AssetManager* const manager = loader != nullptr ? loader->Manager() : nullptr;
    if (!lease) {
        Fail(*entry, lease.Error());
    } else if (manager == nullptr) {
        Fail(*entry, ErrorCode::DependencyFailed);
    } else {
        Read(*manager, lease.Value(), *entry);
    }

    ++readySerial_;
}

void TerrainSplineWorldMeshBoxes::Read(AssetManager& manager, const AssetLease& lease,
                                       Entry& entry) noexcept {
    ErrorCode error = ErrorCode::None;
    const auto opened = manager.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto mesh = registry.Resolve<StaticMesh>(registry.OwnerAccess(), object);
        if (!mesh) {
            error = mesh.Error();
            return;
        }

        auto value = mesh.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        // StaticMeshLoadInfo::sourceBounds와 같은 값이다.
        const StaticMeshRenderData& data = value.Value()->renderData;
        entry.bounds = StaticMeshComponentBounds(data.box, data.sphereRadius);
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        Fail(entry, error);
        return;
    }

    entry.state = State::Ready;
}

void TerrainSplineWorldMeshBoxes::Fail(Entry& entry, ErrorCode error) noexcept {
    entry.state = State::Failed;
    // 읽는 중이라는 답과 섞이지 않게 한다.
    entry.error = error == ErrorCode::NotReady ? ErrorCode::DependencyFailed : error;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
