#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/RootTransformSaveSwap.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Actor를 따로 저장하는 동안 root component의 자리를 바꿔 두는 구간이다
// (Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md 16.45.21절 M1).
namespace rocks {

namespace {

constexpr LogCategory LogRootTransformSave{"World"};

template <class T>
void SwapValues(T& left, T& right) noexcept {
    const T kept = left;
    left = right;
    right = kept;
}

} // namespace

RootTransformSaveSwap::RootTransformSaveSwap(Allocator& allocator) noexcept : saved_(allocator) {
}

RootTransformSaveSwap::~RootTransformSaveSwap() {
    End();
}

void RootTransformSaveSwap::Exchange(SceneComponent& component, Saved& saved) noexcept {
    SwapValues(component.relative_, saved.relative);
    SwapValues(component.attachParent_, saved.parent);
    component.attachSocket_.Swap(saved.socket);
    SwapValues(component.absoluteLocation_, saved.absoluteLocation);
    SwapValues(component.absoluteRotation_, saved.absoluteRotation);
    SwapValues(component.absoluteScale_, saved.absoluteScale);
}

Result<void> RootTransformSaveSwap::Begin(World& world, Span<const ObjectHandle> actors,
                                          const Vec3d& pivot,
                                          const RootAttachmentFilter& filter) noexcept {
    if (active_ || !math::IsFinite(pivot.x) || !math::IsFinite(pivot.y) ||
        !math::IsFinite(pivot.z)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = saved_.GetAllocator();
    HashSet<ObjectHandle> group(allocator);
    for (const ObjectHandle actor : actors) {
        if (auto added = group.Add(actor); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 새 값을 모두 구한 뒤에 바꾼다. 먼저 바꾸면 그 component에 붙은 다른 것의 World 자리가
    // 달라진다.
    Array<Saved> prepared(allocator);
    if (auto reserved = prepared.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const ObjectHandle actor : actors) {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (root.Value().IsNull()) {
            continue;
        }

        Saved saved(allocator);
        saved.component = root.Value();
        ObjectHandle parent{};
        ErrorCode placeError = ErrorCode::None;
        auto read =
            world.With<SceneComponent>(saved.component, [&](SceneComponent& value) noexcept {
                parent = value.attachParent_.Handle();
                saved.relative = value.relative_;
                if (value.HasParentFrame()) {
                    auto placed = value.TryWorldTransform();
                    placeError = placed ? ErrorCode::None : placed.Error();
                    saved.relative = placed ? placed.Value() : value.relative_;
                }
            });
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!parent.IsNull()) {
            auto owner = world.With<SceneComponent>(
                parent, [](SceneComponent& value) noexcept { return value.GetOwner(); });
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (group.Contains(owner.Value()) ||
                (filter.isInside != nullptr && filter.isInside(parent, filter.user))) {
                continue;
            }
        }

        if (placeError != ErrorCode::None) {
            Log::Error(LogRootTransformSave,
                       "A root component cannot be saved on its own; its attach parent shears or "
                       "collapses it, so its place is not a location, rotation and scale ({Error})",
                       ErrorCodeName(placeError));
            return Result<void>::Failure(placeError);
        }

        saved.relative.translation = saved.relative.translation - pivot;
        (void)prepared.TryPushBack(Move(saved));
    }

    registry_ = &registry;
    access_ = access;
    active_ = true;
    saved_ = Move(prepared);
    for (usize index = 0; index < saved_.Size(); ++index) {
        ErrorCode error = ErrorCode::None;
        auto borrowed = registry.ResolveForWrite<SceneComponent>(access, saved_[index].component);
        if (!borrowed) {
            error = borrowed.Error();
        } else if (auto value = borrowed.Value().Get(); !value) {
            error = value.Error();
        } else {
            Exchange(*value.Value(), saved_[index]);
            ++exchanged_;
        }

        if (error != ErrorCode::None) {
            End();
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

void RootTransformSaveSwap::End() noexcept {
    if (!active_) {
        return;
    }

    // Begin이 중간에 실패했으면 바꾼 것만 되돌린다.
    for (usize index = 0; index < exchanged_; ++index) {
        Saved& saved = saved_[index];
        auto borrowed = registry_->ResolveForWrite<SceneComponent>(access_, saved.component);
        if (!borrowed) {
            platform::Fatal("RootTransformSaveSwap could not reach a root component to restore its "
                            "transform");
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            platform::Fatal("RootTransformSaveSwap could not borrow a root component to restore "
                            "its transform");
        }

        Exchange(*value.Value(), saved);
    }

    saved_.Clear();
    exchanged_ = 0;
    registry_ = nullptr;
    access_ = ObjectAccessContext{};
    active_ = false;
}

} // namespace rocks
