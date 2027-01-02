// 저장한 식생을 메시의 인스턴스로 내는 소스(Docs/Design/Foliage 8.9절,
// Docs/Design/Ignis 14.8.11절).
#include <Base/Compiler.h>

#include <FoliageTools/Cells/FoliageInstanceSource.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliagePlacedInstance.h>
#include <Foliage/Display/FoliageInstanceLook.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

constexpr LogCategory LogFoliageInstances{"FoliageInstances"};

// 식생이 있는 칸의 묶음 하나다.
struct FoliageSourceBlock {
    uint32 block = 0;
    AssetId type;
    uint64 revision = 0;
    uint32 count = 0;
    uint32 duplicate = 0;
    ContentHash placements{};
};

// 식생이 있는 묶음을 칸의 순서대로 담는다. 타입의 패키지를 여는 동안 컴포넌트를 빌려 두지 않는다.
Result<void> ListFoliageBlocks(const SavedInstanceInput& input,
                               Array<FoliageSourceBlock>& out) noexcept {
    return input.world->With<FoliageCellComponent>(
        input.component, [&out](FoliageCellComponent& cell) noexcept -> Result<void> {
            const Span<const SoftObjectRef<FoliageType>> types = cell.Types();
            const Span<const FoliageEditBlock> blocks = cell.Blocks();
            for (uint32 block = 0; block < blocks.Size() && block < types.Size(); ++block) {
                const usize count = blocks[block].instances.Size();
                if (count == 0 || types[block].asset.IsNull()) {
                    continue;
                }

                const FoliageSourceBlock found{block,
                                               types[block].asset,
                                               cell.BlockRevision(block),
                                               static_cast<uint32>(count),
                                               cell.DuplicateNumber(block),
                                               cell.PlacementHash(block)};
                if (auto pushed = out.TryPushBack(found); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
}

// 타입 에셋을 편집 중인 그대로 읽는다. reason은 실패한 까닭이다.
Result<FoliageInstanceLook> ReadFoliageLook(const SavedInstanceInput& input, const AssetId& type,
                                            StringView& reason) noexcept {
    using Out = Result<FoliageInstanceLook>;
    EditorPackageSet& packages = *input.packages;
    reason = "it could not be opened";
    auto package = packages.Open(type);
    if (!package) {
        return Out::Failure(package.Error());
    }

    const ObjectAccessContext access = packages.Access();
    auto asset = packages.Registry().FindChild(access, package.Value(), StringView());
    if (!asset) {
        return Out::Failure(asset.Error());
    }

    return FoliageInstanceLook::Read(packages.Registry(), access, asset.Value(), *input.world,
                                     reason);
}

// 조각의 변환마다 묶음 하나를 더한다.
Result<void> AddFoliageGroups(const FoliageSourceBlock& block, const FoliageInstanceLook& look,
                              const FoliageMeshPiece& piece,
                              Array<SavedInstanceGroup>& out) noexcept {
    for (uint32 index = 0; index < piece.transforms.Size(); ++index) {
        SavedInstanceGroup group(out.GetAllocator());
        group.group = block.type;
        group.part = piece.part;
        group.partInstance = index;
        group.duplicate = block.duplicate;
        group.block = block.block;
        group.revision = block.revision;
        group.count = block.count;
        if (index == 0) {
            group.placedHash = piece.HashPlaced(block.placements);
        }

        group.mesh = piece.mesh.asset;
        group.mobility = look.mobility;
        group.castShadow = look.castShadow;
        group.castStaticShadow = look.castStaticShadow;
        group.castShadowAsTwoSided = look.castShadowAsTwoSided;
        group.visibleInReflectionCaptures = look.visibleInReflectionCaptures;
        group.followsDensityScale = look.followsDensityScale;
        group.discardedOnLoad = look.discardedOnLoad;
        for (const SoftObjectRef<MaterialBase>& material : piece.overrideMaterials) {
            if (auto pushed = group.overrideMaterials.TryPushBack(material.asset); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.TryPushBack(Move(group)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 목록을 얻은 뒤 타입이 바뀌어 그 조각이 없어졌으면 null이다.
const FoliageMeshPiece* FindFoliagePiece(const FoliageInstanceLook& look,
                                         const SavedInstanceGroup& group) noexcept {
    for (const FoliageMeshPiece& piece : look.pieces) {
        if (piece.part == group.part) {
            return piece.mesh.asset == group.mesh && group.partInstance < piece.transforms.Size()
                       ? &piece
                       : nullptr;
        }
    }

    return nullptr;
}

// instances를 조각의 자리로 옮겨 담는다.
Result<void> PlaceFoliageInstances(Span<const FoliageInstance> instances,
                                   const FoliageMeshPiece& piece, uint32 partInstance,
                                   SavedInstances& out) noexcept {
    if (auto reserved = out.ids.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.transforms.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageInstance& instance : instances) {
        auto pose = FoliagePlacedInstance{.position = instance.position,
                                          .rotation = instance.rotation,
                                          .scale = instance.scale}
                        .ToTransform();
        if (!pose) {
            return Result<void>::Failure(pose.Error());
        }

        (void)out.ids.TryPushBack(instance.id);
        (void)out.transforms.TryPushBack(piece.Place(pose.Value(), partInstance));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FoliageInstanceSource::ListGroups(const SavedInstanceInput& input,
                                               SavedInstanceGroups& out) const noexcept {
    Array<FoliageSourceBlock> blocks(FoliageAllocator());
    if (auto listed = ListFoliageBlocks(input, blocks); !listed) {
        return listed;
    }

    for (const FoliageSourceBlock& block : blocks) {
        // 읽지 못한 타입도 적는다. 고치면 묶음이 생긴다.
        if (auto noted = out.dependencies.TryPushBack(block.type); !noted) {
            return noted;
        }

        StringView reason;
        auto look = ReadFoliageLook(input, block.type, reason);
        if (!look && look.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(look.Error());
        }

        if (!look) {
            Log::Warning(LogFoliageInstances,
                         "Foliage type {Type} is left out with its {Count} instances in one cell: "
                         "{Reason} ({Error})",
                         block.type, block.count, reason, ErrorCodeName(look.Error()));
            continue;
        }

        for (const FoliageMeshPiece& piece : look.Value().pieces) {
            if (auto added = AddFoliageGroups(block, look.Value(), piece, out.groups); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageInstanceSource::ReadInstances(const SavedInstanceInput& input,
                                                  const SavedInstanceGroup& group, uint32 first,
                                                  uint32 count,
                                                  SavedInstances& out) const noexcept {
    out.ids.Clear();
    out.transforms.Clear();
    if (first > group.count || count > group.count - first) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringView reason;
    auto look = ReadFoliageLook(input, group.group, reason);
    if (!look && look.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(look.Error());
    }

    const FoliageMeshPiece* piece = look ? FindFoliagePiece(look.Value(), group) : nullptr;
    if (piece == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return input.world->With<FoliageCellComponent>(
        input.component, [&](FoliageCellComponent& cell) noexcept -> Result<void> {
            // 판이 같으면 묶음의 식생도 그대로다. 되돌리기가 타입 표를 통째로 바꿀 수 있어 타입도
            // 본다.
            if (group.block >= cell.Types().Size() || group.block >= cell.Blocks().Size() ||
                cell.Types()[group.block].asset != group.group ||
                cell.BlockRevision(group.block) != group.revision ||
                cell.Blocks()[group.block].instances.Size() != group.count) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            return PlaceFoliageInstances(
                cell.Blocks()[group.block].instances.View().Slice(first, count), *piece,
                group.partInstance, out);
        });
}

#else

Result<void> FoliageInstanceSource::ListGroups(const SavedInstanceInput&,
                                               SavedInstanceGroups&) const noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> FoliageInstanceSource::ReadInstances(const SavedInstanceInput&,
                                                  const SavedInstanceGroup&, uint32, uint32,
                                                  SavedInstances&) const noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

#endif

} // namespace rocks
