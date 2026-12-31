#include "FoliageToolTypes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "FoliageTypeSources.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Task/TaskLane.h>
#include <World/World.h>

namespace rocks {

namespace {

// source의 객체를 Type으로 빌려 read를 부른다. read의 결과를 그대로 준다. 오류: 다른 타입
// TypeMismatch, 그사이 닫힌 에셋.
template <class Type, class Read>
Result<void> WithFoliageSource(const FoliageTypeSource& source, Read&& read) noexcept {
    ObjectRegistry& registry = *source.registry;
    auto pointer = registry.Resolve<Type>(registry.OwnerAccess(), source.asset);
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    auto borrowed = pointer.Value().Get();
    return borrowed ? read(*borrowed.Value()) : Result<void>::Failure(borrowed.Error());
}

} // namespace

FoliageToolTypes::FoliageToolTypes(World& world, FoliageTypeSources& sources) noexcept
    : world_(world), sources_(sources) {
}

Result<void> FoliageToolTypes::Refresh() noexcept {
    const auto* foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto listed = foliage->AppendCells(cells); !listed) {
        return listed;
    }

    for (const ObjectHandle cell : cells) {
        auto added = Result<void>::Success();
        // 지우는 중인 칸은 With가 실패한다. 없는 것으로 본다.
        (void)world_.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& value) noexcept {
                for (usize block = 0; added && block < value.Types().Size(); ++block) {
                    // 모두 지운 타입의 줄은 정리할 때까지 남는다.
                    const bool isUsed = block < value.Blocks().Size() &&
                                        !value.Blocks()[block].instances.IsEmpty() &&
                                        !value.Types()[block].IsNull();
                    if (isUsed) {
                        added = Add(value.Types()[block]);
                    }
                }
            });
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageToolTypes::Add(const SoftObjectRef<FoliageType>& type) noexcept {
    if (type.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(type.asset) != nullptr) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<FoliageToolType>::TryMake(FoliageAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto copied = made.Value()->type.TryAssign(type.asset, type.objectPath.View());
    return copied ? types_.TryPushBack(Move(made.Value())) : Move(copied);
}

const FoliageToolType* FoliageToolTypes::Find(const AssetId& type) const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->type.asset == type) {
            return each.Get();
        }
    }

    return nullptr;
}

bool FoliageToolTypes::SetEnabled(const AssetId& type, bool isEnabled) noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        if (each->type.asset == type) {
            each->isEnabled = isEnabled;
            return true;
        }
    }

    return false;
}

bool FoliageToolTypes::HasEnabled() const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isEnabled) {
            return true;
        }
    }

    return false;
}

void FoliageToolTypes::Reread() noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        each->isStale = true;
        // 앞에 실패한 요청은 다시 한다. 그사이 저장했을 수 있다.
        if (each->loadEnd && each->loadEnd->failure != ErrorCode::None) {
            each->ticket = {};
            each->loadEnd = {};
        }
    }
}

void FoliageToolTypes::Update() noexcept {
    for (UniquePtr<FoliageToolType>& each : types_) {
        FoliageToolType& entry = *each;
        if (!entry.isStale) {
            continue;
        }

        const Result<void> read = Read(entry);
        const ErrorCode problem = read ? ErrorCode::None : read.Error();
        entry.isStale = problem == ErrorCode::NotReady;
        if (problem != ErrorCode::None && problem != ErrorCode::NotReady &&
            problem != entry.problem) {
            Log::Warning(LogFoliageEditor, "Foliage type {Type} cannot be painted: {Error}",
                         entry.type.asset, ErrorCodeName(problem));
        }

        // 기다리는 동안에는 앞의 까닭을 두어 같은 Warning을 되풀이하지 않는다.
        if (!entry.isStale || entry.problem == ErrorCode::None) {
            entry.problem = problem;
        }
    }
}

Result<void> FoliageToolTypes::Read(FoliageToolType& entry) noexcept {
    auto source = sources_.Open(entry.type.asset);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    ObjectAccessScope scope(source.Value().registry->OwnerAccess());
    auto actor = ReadActor(entry, source.Value());
    return !actor && actor.Error() == ErrorCode::TypeMismatch ? ReadMesh(entry, source.Value())
                                                              : Move(actor);
}

Result<void> FoliageToolTypes::ReadActor(FoliageToolType& entry,
                                         const FoliageTypeSource& source) noexcept {
    ClassRef<Actor> actorClass;
    auto known = WithFoliageSource<FoliageTypeActor>(
        source, [&actorClass](const FoliageTypeActor& type) noexcept {
            actorClass = type.actorClass;
            return Result<void>::Success();
        });
    if (!known) {
        return known;
    }

    if (!entry.probe || entry.probedClass != actorClass.Id()) {
        entry.probe.Reset();
        auto begun = FoliageActorProbe::Begin(world_, actorClass);
        if (!begun) {
            return Result<void>::Failure(begun.Error());
        }

        auto kept = UniquePtr<FoliageActorProbe>::TryMake(FoliageAllocator(), Move(begun.Value()));
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        entry.probe = Move(kept.Value());
        entry.probedClass = actorClass.Id();
    }

    auto shape = entry.probe->Measure();
    if (!shape) {
        if (shape.Error() != ErrorCode::NotReady) {
            // 재는 Actor가 없어졌다. 다음에 다시 만든다.
            entry.probe.Reset();
        }

        return Result<void>::Failure(shape.Error());
    }

    return WithFoliageSource<FoliageTypeActor>(
        source, [&](const FoliageTypeActor& type) noexcept -> Result<void> {
            auto made = FoliagePaintType::CaptureActor(world_, entry.type, type, shape.Value());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            entry.paint.Emplace(Move(made.Value()));
            return Result<void>::Success();
        });
}

Result<void> FoliageToolTypes::ReadMesh(FoliageToolType& entry,
                                        const FoliageTypeSource& source) noexcept {
    if (auto loading = Load(entry); !loading) {
        return loading;
    }

    return WithFoliageSource<FoliageType>(
        source, [&](const FoliageType& type) noexcept -> Result<void> {
            auto made = FoliagePaintType::Capture(world_, entry.type, type);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            entry.paint.Emplace(Move(made.Value()));
            return Result<void>::Success();
        });
}

Result<void> FoliageToolTypes::Load(FoliageToolType& entry) noexcept {
    if (entry.loadEnd) {
        return entry.loadEnd->failure == ErrorCode::None
                   ? Result<void>::Success()
                   : Result<void>::Failure(entry.loadEnd->failure);
    }

    auto* loader = world_.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto end = SharedPtr<FoliageToolType::LoadEnd>::TryMake(FoliageAllocator());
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
    request.id = entry.type.asset;
    auto ticket = manager->RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    if (auto listening = manager->OnReady(ticket.Value(), TaskLane::Game, Move(ready.Value()));
        !listening) {
        return listening;
    }

    entry.ticket = Move(ticket.Value());
    entry.loadEnd = Move(end.Value());
    return Result<void>::Success();
}

bool FoliageToolTypes::IsWaiting() const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isStale) {
            return true;
        }
    }

    return false;
}

Result<void> FoliageToolTypes::AppendReady(Array<const FoliagePaintType*>& out,
                                           Which which) const noexcept {
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (!each->paint || (which == Which::Enabled && !each->isEnabled)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(&*each->paint); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

double FoliageToolTypes::LargestSingleRadius() const noexcept {
    double largest = 0.0;
    for (const UniquePtr<FoliageToolType>& each : types_) {
        if (each->isEnabled && each->paint) {
            largest = math::Max(largest, static_cast<double>(each->paint->Rules().Radius(true)));
        }
    }

    return largest;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
