#include "SmartObjectDrawSource.h"

#include "SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

SmartObjectDrawSource::SmartObjectDrawSource(World& world, ObjectHandle owner,
                                             DrawFunction draw) noexcept
    : world_(world), owner_(owner), draw_(draw) {
}

SmartObjectDrawSource::~SmartObjectDrawSource() {
    if (!attached_) {
        return;
    }

    if (auto* lines = world_.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }
}

Result<UniquePtr<SmartObjectDrawSource>>
SmartObjectDrawSource::Attach(World& world, ObjectHandle owner, DrawFunction draw,
                              Allocator& allocator) noexcept {
    using Output = Result<UniquePtr<SmartObjectDrawSource>>;
#if ROCKS_DEBUG_DRAWING
    auto made = UniquePtr<SmartObjectDrawSource>::TryMake(allocator, world, owner, draw);
    if (!made) {
        return Output::Failure(made.Error());
    }

    if (auto* lines = world.GetSubsystem<LineBatchSubsystem>()) {
        const auto added = lines->AddSource(*made.Value());
        made.Value()->attached_ = added.IsOk();
        if (!added) {
            Log::Warning(LogSmartObjects, "Smart objects will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    return Output::Success(Move(made.Value()));
#else
    (void)world;
    (void)owner;
    (void)draw;
    (void)allocator;
    return Output::Success(UniquePtr<SmartObjectDrawSource>());
#endif
}

void SmartObjectDrawSource::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    draw_(world_, owner_, out);
}

} // namespace rocks::detail
