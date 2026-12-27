// 절차 메시에서 읽은 값을 새 정적 메시 에셋에 쓴다(Docs/Design/DynamicMesh 4.7절).
#include "EditorProceduralMeshLog.h"
#include "StaticMeshDraft.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor {

namespace {

// 메모리 저장소의 byte를 새 에셋의 저장소로 옮기고 참조를 바꾼다.
Result<void> StageBulkRef(const AssetCreateInitArgs& args, MemoryBulkSource& bulk,
                          BulkDataRef& ref) noexcept {
    auto bytes = bulk.ReadBulk(ref);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<uint8> copy(args.packages.Registry().ObjectAllocator());
    if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    auto staged = args.packages.StageBulk(args.asset, Move(copy));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ref = staged.Value();
    return Result<void>::Success();
}

Result<void> StoreSource(const AssetCreateInitArgs& args, const MeshSource& mesh, NamePool& names,
                         MeshSourceData& data) noexcept {
    MemoryBulkSource bulk(args.packages.Registry().ObjectAllocator());
    if (auto stored = mesh.Store(bulk, names, data); !stored) {
        return stored;
    }
    if (auto staged = StageBulkRef(args, bulk, data.topology); !staged) {
        return staged;
    }
    for (MeshAttributeRecord& record : data.attributes) {
        if (auto staged = StageBulkRef(args, bulk, record.data); !staged) {
            return staged;
        }
    }

    return Result<void>::Success();
}

Result<void> StoreConvexes(const AssetCreateInitArgs& args, Span<const ConvexGeometry> geometries,
                           Array<CollisionConvex>& convexes) noexcept {
    for (const ConvexGeometry& geometry : geometries) {
        MemoryBulkSource bulk(args.packages.Registry().ObjectAllocator());
        CollisionConvex convex;
        if (auto stored = StoreConvexGeometry(geometry, bulk, convex); !stored) {
            return stored;
        }
        if (auto staged = StageBulkRef(args, bulk, convex.vertices); !staged) {
            return staged;
        }
        if (auto staged = StageBulkRef(args, bulk, convex.indices); !staged) {
            return staged;
        }
        if (auto added = convexes.TryPushBack(convex); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> OpenMaterial(EditorPackageSet& packages, AssetId id) noexcept {
    auto package = packages.Open(id);
    if (!package) {
        return package;
    }

    ObjectRegistry& registry = packages.Registry();
    auto asset = registry.FindChild(packages.Access(), package.Value(), StringView());
    if (!asset) {
        return asset;
    }

    auto type = registry.AcquireType(packages.Access(), asset.Value());
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }
    if (!type.Value().IsA(TypeIdOf<MaterialBase>())) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }
    return asset;
}

// 슬롯마다의 머티리얼이다. 열지 못한 것은 비운다.
Result<void> OpenMaterials(EditorPackageSet& packages, Span<const StaticMeshDraftSlot> slots,
                           Array<ObjectHandle>& materials) noexcept {
    for (const StaticMeshDraftSlot& slot : slots) {
        ObjectHandle material;
        if (!slot.material.IsNull()) {
            auto opened = OpenMaterial(packages, slot.material);
            if (opened) {
                material = opened.Value();
            } else {
                Log::Warning(LogEditorProceduralMesh,
                             "Material {Material} of section {Section} could not be opened "
                             "({Error}); its slot in the new static mesh is empty",
                             slot.material, slot.section, ErrorCodeName(opened.Error()));
            }
        }
        if (auto added = materials.TryPushBack(material); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

StaticMeshSourceLod MakeLod(Allocator& allocator, uint32 uvChannels) noexcept {
    StaticMeshSourceLod lod(allocator);
    lod.hasSource = true;
    lod.screenSize.defaultValue = 1.0f;
    // 컴포넌트의 법선과 접선을 그대로 쓴다.
    lod.build.recomputeNormals = false;
    lod.build.recomputeTangents = false;
    // 가까운 꼭짓점을 같은 자리로 보지 않는다. 자리가 똑같은 삼각형만 빌드가 지운다.
    lod.build.removeDegenerates = false;
    lod.build.generateLightmapUVs = true;
    lod.build.srcLightmapIndex = 0;
    lod.build.dstLightmapIndex = static_cast<int32>(uvChannels);
    return lod;
}

Result<void> WriteSlots(const AssetCreateInitArgs& args, NamePool& names,
                        Span<const StaticMeshDraftSlot> slots, Span<const ObjectHandle> materials,
                        StaticMesh& mesh) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    for (usize index = 0; index < slots.Size(); ++index) {
        auto text = StaticMeshDraftSlotName(registry.ObjectAllocator(), slots[index]);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        auto name = names.TryIntern(text.Value().View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto added = registry.AddElement(access, args.object, mesh.materialSlots);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        MeshMaterialSlot& slot = mesh.materialSlots[added.Value()];
        slot.slotName = name.Value();
        slot.importedSlotName = name.Value();
        if (auto set = registry.SetElementReference(access, args.object, mesh.materialSlots,
                                                    added.Value(), slot.material, materials[index]);
            !set) {
            return set;
        }

        MeshSectionInfoEntry section;
        section.section = static_cast<int32>(index);
        section.info.materialIndex = static_cast<int32>(index);
        section.info.enableCollision = slots[index].collision;
        if (auto pushed = mesh.sectionInfo.TryPushBack(section); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> WriteStaticMeshDraft(const StaticMeshDraft& draft,
                                  const AssetCreateInitArgs& args) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StaticMeshSourceLod lod = MakeLod(allocator, draft.uvChannels);
    if (auto stored = StoreSource(args, draft.mesh, *names, lod.source); !stored) {
        return stored;
    }

    Array<CollisionConvex> convexes(allocator);
    if (auto stored = StoreConvexes(args, draft.convexes.View(), convexes); !stored) {
        return stored;
    }

    Array<ObjectHandle> materials(allocator);
    if (auto opened = OpenMaterials(args.packages, draft.slots.View(), materials); !opened) {
        return opened;
    }

    // 패키지를 여는 일은 객체를 빌리기 전에 끝낸다.
    auto borrowed = registry.ResolveForWrite<StaticMesh>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    StaticMesh& mesh = *value.Value();
    mesh.lightMapCoordinateIndex = lod.build.dstLightmapIndex;
    mesh.complexity =
        draft.complexAsSimple ? CollisionComplexity::ComplexAsSimple : CollisionComplexity::Default;
    // 컴포넌트의 삼각형 충돌은 늘 양면이다.
    mesh.doubleSidedGeometry = true;
    mesh.simpleCollision.convexes = Move(convexes);
    if (auto added = mesh.sourceLods.TryPushBack(Move(lod)); !added) {
        return added;
    }

    return WriteSlots(args, *names, draft.slots.View(), materials.View(), mesh);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
