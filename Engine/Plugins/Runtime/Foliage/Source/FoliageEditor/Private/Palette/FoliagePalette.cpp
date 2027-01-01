#include "FoliagePalette.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliagePaletteActor.generated.h>
#include <Foliage/FoliagePaletteActor.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/World.h>

namespace rocks {

namespace {

using FoliageTypeRefs = Array<SoftObjectRef<FoliageType>>;

constexpr StringView PaletteTypesField = "types";

bool ListsType(Span<const SoftObjectRef<FoliageType>> types, const AssetId& type) noexcept {
    for (const SoftObjectRef<FoliageType>& each : types) {
        if (each.asset == type) {
            return true;
        }
    }

    return false;
}

bool ListsId(Span<const AssetId> ids, const AssetId& id) noexcept {
    for (const AssetId& each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

Result<void> AppendTypeRef(FoliageTypeRefs& out, const SoftObjectRef<FoliageType>& type) noexcept {
    auto copy = type.TryClone(FoliageAllocator());
    return copy ? out.TryPushBack(Move(copy.Value())) : Result<void>::Failure(copy.Error());
}

// palettes의 살아 있는 것만 out에 담는다.
Result<void> AppendPalettes(World& world, Array<ObjectHandle>& out) noexcept {
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Result<void>::Success();
    }

    for (const ObjectHandle palette : foliage->Palettes()) {
        if (world.With<FoliagePaletteActor>(palette, [](FoliagePaletteActor&) noexcept {})) {
            if (auto pushed = out.TryPushBack(palette); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// change를 반영한 목록이다. 바뀌었으면 참이다.
Result<bool> ChangePaletteTypes(FoliageTypeRefs& types,
                                const FoliagePaletteChange& change) noexcept {
    FoliageTypeRefs next(FoliageAllocator());
    bool isChanged = false;
    for (const SoftObjectRef<FoliageType>& type : types) {
        if (ListsId(change.removed, type.asset)) {
            isChanged = true;
        } else if (auto kept = AppendTypeRef(next, type); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    for (const SoftObjectRef<FoliageType>& type : change.added) {
        if (type.asset.IsNull()) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (!ListsType(next.View(), type.asset)) {
            isChanged = true;
            if (auto added = AppendTypeRef(next, type); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    types = Move(next);
    return Result<bool>::Success(isChanged);
}

// 팔레트 Actor에 목록을 넣는다.
struct PaletteWrite {
    World& world;
    // 넣으면 비워진다. 쓸 Actor는 하나다.
    FoliageTypeRefs& types;

    Result<void> Into(ObjectHandle palette) noexcept {
        return world.With<FoliagePaletteActor>(
            palette, [this](FoliagePaletteActor& actor) noexcept { actor.types = Move(types); });
    }

    static Result<void> Prepare(World&, ObjectHandle actor, void* user) noexcept {
        return static_cast<PaletteWrite*>(user)->Into(actor);
    }

    static EditWrite Write(void* user, ObjectHandle object, uint32) noexcept {
        const Result<void> done = static_cast<PaletteWrite*>(user)->Into(object);
        return done ? EditWrite{.state = EditWriteState::Written, .changed = true}
                    : EditWrite{.error = done.Error()};
    }
};

Result<void> WritePalette(PaletteWrite& write, ObjectHandle palette) noexcept {
    ObjectRegistry& registry = write.world.Objects();
    PropertyPathBuffer path;
    if (auto parsed =
            ParsePropertyPath(registry, write.world.Access(), palette, PaletteTypesField, path);
        !parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    const EditItem items[] = {{.path = path.View(), .kind = EditChangeKind::Committed}};
    const EditRequest request{.objects = Span<const ObjectHandle>(&palette, 1),
                              .items = items,
                              .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(registry, write.world.Access(), request, &PaletteWrite::Write, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    return edited.Value().written == 1 ? Result<void>::Success()
                                       : Result<void>::Failure(edited.Value().firstError);
}

} // namespace

Result<void> AppendFoliagePalette(World& world, Array<SoftObjectRef<FoliageType>>& out) noexcept {
    Array<ObjectHandle> palettes(FoliageAllocator());
    auto listed = AppendPalettes(world, palettes);
    for (usize index = 0; listed && index < palettes.Size(); ++index) {
        (void)world.With<FoliagePaletteActor>(
            palettes[index], [&](const FoliagePaletteActor& palette) noexcept {
                for (const SoftObjectRef<FoliageType>& type : palette.types) {
                    if (listed && !type.IsNull() && !ListsType(out.View(), type.asset)) {
                        listed = AppendTypeRef(out, type);
                    }
                }
            });
    }

    return listed;
}

Result<bool> EditFoliagePalette(World& world, editor::TransactionHistory& history,
                                const FoliagePaletteChange& change) noexcept {
    FoliageTypeRefs types(FoliageAllocator());
    if (auto listed = AppendFoliagePalette(world, types); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    auto changed = ChangePaletteTypes(types, change);
    if (!changed || !changed.Value()) {
        return changed;
    }

    Array<ObjectHandle> palettes(FoliageAllocator());
    if (auto listed = AppendPalettes(world, palettes); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    // 첫 팔레트에 쓰고 나머지는 지운다. 비면 모두 지운다.
    const bool isEmpty = types.IsEmpty();
    PaletteWrite write{world, types};
    if (!isEmpty && palettes.IsEmpty()) {
        // 편집기가 연 레벨에 둔다. 정하지 않으면 저장되지 않는 영구 Level에 생긴다.
        auto spawned = editor::SpawnActorRecorded<FoliagePaletteActor>(
            history, world, SpawnParams::At(Transform{}, FoliageDefaultLevel(world)),
            editor::SpawnPrepare{&PaletteWrite::Prepare, &write});
        return spawned ? Result<bool>::Success(true) : Result<bool>::Failure(spawned.Error());
    }

    if (!isEmpty) {
        if (auto written = WritePalette(write, palettes[0]); !written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    const Span<const ObjectHandle> all = palettes.View();
    const Span<const ObjectHandle> extra = isEmpty ? all : all.Slice(1, all.Size() - 1);
    if (!extra.IsEmpty()) {
        if (auto destroyed = editor::DestroyActorsRecorded(history, world, extra); !destroyed) {
            return Result<bool>::Failure(destroyed.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
