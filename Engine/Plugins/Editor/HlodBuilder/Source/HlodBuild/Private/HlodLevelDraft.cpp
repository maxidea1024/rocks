#include <HlodBuild/HlodLevelDraft.h>

#include "HlodBuildLog.h"
#include "HlodTemporaryPackages.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <HlodBuild/HlodPublishRecord.h>
#include <HlodBuild/MakeHlodActor.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView LevelStem = "Level";

bool IsHlodActor(World& world, ObjectHandle actor) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    return type && type.Value().IsNativeA(NativeTypeKey<HlodActor>());
}

} // namespace

HlodLevelDraft::HlodLevelDraft(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> HlodLevelDraft::Open(const EditorLevelWorldDesc& desc, AssetId previous) noexcept {
    if (world_.Get() != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    packages_ = desc.packages;
    types_ = desc.types;
    if (!previous.IsNull()) {
        auto opened = OpenPrevious(desc, previous);
        if (!opened || !level_.IsNull()) {
            return opened;
        }
    }

    if (auto opened = OpenWorld(desc); !opened) {
        return opened;
    }

    auto made = GetWorld().CreateLevel(LevelStem);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    level_ = made.Value();
    return Result<void>::Success();
}

Result<void> HlodLevelDraft::OpenWorld(const EditorLevelWorldDesc& desc) noexcept {
    auto made = UniquePtr<EditorLevelWorld>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto opened = made.Value()->Open(desc); !opened) {
        return opened;
    }

    world_ = Move(made.Value());
    return Result<void>::Success();
}

// 온전히 열지 못하면 level_이 빈 채로 성공한다.
Result<void> HlodLevelDraft::OpenPrevious(const EditorLevelWorldDesc& desc,
                                          AssetId previous) noexcept {
    if (auto opened = OpenWorld(desc); !opened) {
        return opened;
    }

    auto level = world_->OpenLevelDetached(previous, nullptr);
    if (level && !level.Value().readOnly) {
        level_ = level.Value().level;
        return Result<void>::Success();
    }

    world_.Reset();
    if (!level && level.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(level.Error());
    }

    Log::Warning(LogHlodBuild,
                 "The previous HLOD level {Level} could not be read completely ({Error}), so all "
                 "of its stand-ins are baked again",
                 previous.value, ErrorCodeName(level ? ErrorCode::CorruptData : level.Error()));
    return Result<void>::Success();
}

ObjectHandle HlodLevelDraft::Find(const Guid& entity) noexcept {
    World& world = GetWorld();
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    return !actor.IsNull() && IsHlodActor(world, actor) ? actor : ObjectHandle{};
}

Result<ObjectHandle> HlodLevelDraft::Put(const HlodActorRequest& request) noexcept {
    World& world = GetWorld();
    if (const ObjectHandle old = Find(request.entity); !old.IsNull()) {
        if (auto destroyed = world.DestroyActor(old); !destroyed) {
            return Result<ObjectHandle>::Failure(destroyed.Error());
        }
    }

    // entity는 파괴가 끝나야 다시 쓸 수 있다.
    if (!world.IsSettled()) {
        if (auto settled = world.Settle(); !settled) {
            return Result<ObjectHandle>::Failure(settled.Error());
        }
    }

    HlodActorRequest placed = request;
    placed.level = level_;
    return MakeHlodActor(allocator_, world, placed);
}

Result<void> HlodLevelDraft::Retain(Span<const Guid> entities) noexcept {
    HashSet<Guid> kept(allocator_);
    for (const Guid& entity : entities) {
        if (kept.Contains(entity)) {
            continue;
        }

        if (auto added = kept.Add(entity); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    World& world = GetWorld();
    Array<ObjectHandle> dropped(allocator_);
    Result<void> listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed && IsHlodActor(world, actor) && !kept.Contains(world.GetEntityId(actor))) {
            listed = dropped.TryPushBack(actor);
        }
    });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle actor : dropped) {
        if (auto destroyed = world.DestroyActor(actor); !destroyed) {
            return destroyed;
        }
    }

    return world.IsSettled() ? Result<void>::Success() : world.Settle();
}

Result<AssetId> HlodLevelDraft::Save(const AssetDatabaseLock& lock,
                                     const HlodPublishTarget& target) noexcept {
    HlodTemporaryPackages temporary(allocator_, *packages_);
    if (auto begun = temporary.Begin(); !begun) {
        return Result<AssetId>::Failure(begun.Error());
    }

    auto saved = SaveAs(lock, target);
    if (!saved) {
        Log::Error(LogHlodBuild, "The HLOD level of {Level} could not be saved: {Error}",
                   target.levelPath.View(), ErrorCodeName(saved.Error()));
    }

    return saved;
}

Result<AssetId> HlodLevelDraft::SaveAs(const AssetDatabaseLock& lock,
                                       const HlodPublishTarget& target) noexcept {
    using Out = Result<AssetId>;
    World& world = GetWorld();
    if (!world.IsSettled()) {
        if (auto settled = world.Settle(); !settled) {
            return Out::Failure(settled.Error());
        }
    }

    auto text = PickHlodAssetPath(allocator_, *packages_, target.folder.View(), LevelStem);
    if (!text) {
        return Out::Failure(text.Error());
    }

    auto path = ParseLogicalPath(allocator_, text.Value().View());
    if (!path) {
        return Out::Failure(path.Error());
    }

    auto package = NewLevelAsset(allocator_, *packages_, *types_, path.Value());
    if (!package) {
        return Out::Failure(package.Error());
    }

    const AssetId id = packages_->FindByPackage(package.Value())->id;
    auto record = WriteHlodAssetRecord(allocator_, id, target.data);
    if (!record) {
        return Out::Failure(record.Error());
    }

    if (auto set = packages_->SetImportRecord(id, record.Value().View(), target.data); !set) {
        return Out::Failure(set.Error());
    }

    auto saved = SaveLevel(allocator_, *packages_, lock, world, level_, id);
    return saved ? Out::Success(id) : Out::Failure(saved.Error());
}

} // namespace rocks
