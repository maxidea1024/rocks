#include "FoliagePaintReader.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageTypeOpener.h"

#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Task/TaskLane.h>
#include <World/World.h>

namespace rocks {

namespace {

// 열린 에셋 source를 Type으로 읽어 make가 만든 것을 준다.
template <class Type, class Make>
Result<FoliagePaintType> CaptureOpenFoliageType(const FoliageOpenType& source,
                                                Make&& make) noexcept {
    using Out = Result<FoliagePaintType>;
    Optional<FoliagePaintType> paint;
    auto read = WithOpenFoliageType<Type>(source, [&](const Type& type) noexcept -> Result<void> {
        auto made = make(type);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        paint.Emplace(Move(made.Value()));
        return Result<void>::Success();
    });
    return read ? Out::Success(Move(*paint)) : Out::Failure(read.Error());
}

} // namespace

Result<FoliagePaintType> FoliagePaintReader::Read(World& world, FoliageTypeOpener& opener,
                                                  const SoftObjectRef<FoliageType>& type) noexcept {
    auto source = opener.Open(type.asset);
    if (!source) {
        return Result<FoliagePaintType>::Failure(source.Error());
    }

    ObjectAccessScope scope(source.Value().registry->OwnerAccess());
    auto actor = ReadActor(world, source.Value(), type);
    return !actor && actor.Error() == ErrorCode::TypeMismatch
               ? ReadMesh(world, source.Value(), type)
               : Move(actor);
}

void FoliagePaintReader::Retry() noexcept {
    if (loadEnd_ && loadEnd_->failure != ErrorCode::None &&
        loadEnd_->failure != ErrorCode::NotReady) {
        ticket_ = {};
        loadEnd_ = {};
    }
}

Result<FoliagePaintType>
FoliagePaintReader::ReadActor(World& world, const FoliageOpenType& source,
                              const SoftObjectRef<FoliageType>& type) noexcept {
    using Out = Result<FoliagePaintType>;
    ClassRef<Actor> actorClass;
    auto known = WithOpenFoliageType<FoliageTypeActor>(
        source, [&actorClass](const FoliageTypeActor& value) noexcept {
            actorClass = value.actorClass;
            return Result<void>::Success();
        });
    isActor_ = known.IsOk();
    if (!known) {
        return Out::Failure(known.Error());
    }

    if (!probe_ || probedClass_ != actorClass.Id()) {
        probe_.Reset();
        auto begun = FoliageActorProbe::Begin(world, actorClass);
        if (!begun) {
            return Out::Failure(begun.Error());
        }

        auto kept = UniquePtr<FoliageActorProbe>::TryMake(FoliageAllocator(), Move(begun.Value()));
        if (!kept) {
            return Out::Failure(kept.Error());
        }

        probe_ = Move(kept.Value());
        probedClass_ = actorClass.Id();
    }

    auto shape = probe_->Measure();
    if (!shape) {
        if (shape.Error() != ErrorCode::NotReady) {
            // 재는 Actor가 없어졌다. 다음에 다시 만든다.
            probe_.Reset();
        }

        return Out::Failure(shape.Error());
    }

    return CaptureOpenFoliageType<FoliageTypeActor>(
        source, [&](const FoliageTypeActor& value) noexcept {
            return FoliagePaintType::CaptureActor(world, type, value, shape.Value());
        });
}

Result<FoliagePaintType>
FoliagePaintReader::ReadMesh(World& world, const FoliageOpenType& source,
                             const SoftObjectRef<FoliageType>& type) noexcept {
    if (auto loading = Load(world, type.asset); !loading) {
        return Result<FoliagePaintType>::Failure(loading.Error());
    }

    return CaptureOpenFoliageType<FoliageType>(source, [&](const FoliageType& value) noexcept {
        return FoliagePaintType::Capture(world, type, value);
    });
}

Result<void> FoliagePaintReader::Load(World& world, const AssetId& type) noexcept {
    if (loadEnd_) {
        return loadEnd_->failure == ErrorCode::None ? Result<void>::Success()
                                                    : Result<void>::Failure(loadEnd_->failure);
    }

    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto end = SharedPtr<LoadEnd>::TryMake(FoliageAllocator());
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    auto ready = AssetReadyCallback::TryCreate(
        FoliageAllocator(),
        [kept = end.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            kept->failure = lease ? ErrorCode::None : lease.Error();
        });
    if (!ready) {
        return Result<void>::Failure(ready.Error());
    }

    AssetRequest request;
    request.id = type;
    auto ticket = manager->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    if (auto listening = manager->OnReady(ticket.Value(), TaskLane::Game, Move(ready.Value()));
        !listening) {
        return listening;
    }

    ticket_ = Move(ticket.Value());
    loadEnd_ = Move(end.Value());
    // 방금 만든 에셋은 준비가 끝나야 로더의 테이블에 생긴다. 그 전에 읽으면 없는 에셋으로 보인다.
    return Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
