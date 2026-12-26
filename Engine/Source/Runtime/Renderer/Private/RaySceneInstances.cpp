#include <Renderer/RaySceneInstances.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/AccelerationStructure.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

namespace {

// 구획의 flag다. 그리지 않는 구획은 RayGeometryHidden이다.
uint32 RayGeometryFlagsOf(const RenderScene& scene, const RenderMaterialTable& materials,
                          uint32 row, uint32 section) noexcept {
    const SectionMaterialChoice choice = scene.SectionStates(row)[section].choice;
    const RenderMaterial* material = nullptr;
    if (choice == SectionMaterialChoice::Own) {
        material = materials.Find(scene.SectionMaterials(row)[section]);
    } else if (choice == SectionMaterialChoice::EngineDefault) {
        material = materials.FindEngineDefault();
    }

    if (material == nullptr || material->traits.domain != MaterialDomain::Surface ||
        SkyPassNeeded(material->traits) || SingleLayerWaterPassNeeded(material->traits)) {
        return RayGeometryHidden;
    }

    uint32 flags = 0;
    if (material->traits.blendMode == BlendMode::Masked) {
        flags |= RayGeometryMasked;
    } else if (TranslucentPassNeeded(material->traits)) {
        flags |= RayGeometryTranslucent;
    }

    if (material->state.twoSided) {
        flags |= RayGeometryTwoSided;
    }

    if (material->state.castsShadow && material->traits.blendMode != BlendMode::Additive) {
        flags |= RayGeometryCastShadow;
    }

    return flags;
}

// 구획 하나를 인스턴스의 마스크와 flag에 더한다.
void AddRaySection(uint32 sectionFlags, uint32 rowFlags, bool first, uint32& firstFlags,
                   RayInstanceTraits& traits) noexcept {
    constexpr uint32 NonOpaque = RayGeometryMasked | RayGeometryTranslucent | RayGeometryHidden;
    if (first) {
        firstFlags = sectionFlags;
    }

    // 구획마다 그림자 설정이 다르면 광선이 구획을 봐야 한다.
    traits.forceNonOpaque = traits.forceNonOpaque || (sectionFlags & NonOpaque) != 0 ||
                            ((sectionFlags ^ firstFlags) & RayGeometryCastShadow) != 0;
    if ((sectionFlags & RayGeometryHidden) != 0) {
        return;
    }

    const bool translucent = (sectionFlags & RayGeometryTranslucent) != 0;
    const bool seen = (rowFlags & (RenderInstanceVisible | RenderInstanceIndirectWhileHidden)) != 0;
    if (seen) {
        traits.mask |= translucent ? RayMaskTranslucent : RayMaskOpaque | RayMaskOpaqueReflection;
    }

    if ((rowFlags & RenderInstanceCastShadow) != 0 && (sectionFlags & RayGeometryCastShadow) != 0) {
        traits.mask |= translucent ? RayMaskTranslucentShadow : RayMaskOpaqueShadow;
    }

    traits.twoSided = traits.twoSided || (sectionFlags & RayGeometryTwoSided) != 0;
}

graphics::RayInstanceFlags RayInstanceFlagsOf(const RayInstanceTraits& traits) noexcept {
    using Flags = graphics::RayInstanceFlags;
    // 앞면은 늘 반시계다. 거울상 변환이어도 두 API가 물체 공간에서 정하므로 뒤집지 않는다(RYD18).
    return Flags::FrontCounterClockwise |
           (traits.twoSided ? Flags::DisableTriangleCull : Flags::None) |
           (traits.forceNonOpaque ? Flags::ForceNonOpaque : Flags::None);
}

} // namespace

RaySurfaceKind RaySurfaceOf(const RenderScene& scene, uint32 row,
                            Span<const RaySceneViewDesc> views,
                            const RaySceneSettings& settings) noexcept {
    const RenderInstanceKind kind = scene.Kind(row);
    if (kind == RenderInstanceKind::SkinnedMesh) {
        return settings.skinnedMeshes ? RaySurfaceKind::Deformed : RaySurfaceKind::None;
    }

    if (kind != RenderInstanceKind::StaticMesh) {
        return RaySurfaceKind::None;
    }

    if (!scene.WorldOffsetActive(row) || settings.worldOffset == RayWorldOffsetMode::Undeformed) {
        return RaySurfaceKind::Shared;
    }

    if (settings.worldOffset == RayWorldOffsetMode::Exclude) {
        return RaySurfaceKind::None;
    }

    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    const double reach = settings.worldOffsetRadius + bounds.sphereRadius;
    bool close = settings.worldOffsetRadius == 0.0;
    for (const RaySceneViewDesc& view : views) {
        close = close || (bounds.origin - view.origin).LengthSquared() <= math::Square(reach);
    }

    return close ? RaySurfaceKind::Deformed : RaySurfaceKind::Shared;
}

RaySceneInstances::RaySceneInstances(Allocator& allocator) noexcept
    : rows_(allocator), views_(allocator), candidates_(allocator), records_(allocator),
      ranges_(allocator, graphics::MaxRayInstanceValue), dirty_(allocator) {
}

Result<void> RaySceneInstances::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                       const RenderMeshTable& meshes,
                                       const RenderMaterialTable& materials,
                                       RayGeometryCache& geometries,
                                       Span<const RaySceneViewDesc> views,
                                       const RaySceneSettings& settings, uint64 frame) noexcept {
    views_.Clear();
    candidates_.Clear();
    const uint32 rowCount = scene.RowCount();
    if (rows_.Size() < rowCount) {
        if (auto sized = rows_.TryResize(rowCount); !sized) {
            return sized;
        }
    }

    for (uint32 row = 0; row < rowCount; ++row) {
        if (rows_[row].records.count != 0 &&
            (!scene.IsRowAlive(row) || scene.Generation(row) != rows_[row].generation)) {
            FreeRecords(rows_[row]);
        }
    }

    for (const RaySceneViewDesc& view : views) {
        RaySceneViewInstances out;
        out.view = view.view;
        out.origin = view.origin;
        out.candidates.first = static_cast<uint32>(candidates_.Size());
        const RayCullingView culling =
            MakeRayCullingView(settings, view.origin, scene.ViewDistanceScale());
        for (uint32 row = 0; row < rowCount; ++row) {
            constexpr uint32 AnyUse = RenderInstanceVisible | RenderInstanceCastShadow |
                                      RenderInstanceIndirectWhileHidden;
            if (!scene.IsRowAlive(row) || (scene.Flags(row) & AnyUse) == 0) {
                continue;
            }

            const RaySurfaceKind surface = RaySurfaceOf(scene, row, views, settings);
            if (surface == RaySurfaceKind::None) {
                continue;
            }

            const uint32 gpuRow = gpuScene.GpuRowOf(row);
            if (gpuRow == NoGpuSceneRow || gpuRow > graphics::MaxRayInstanceValue) {
                continue;
            }

            if (IsRayInstanceCulled(culling, scene.WorldBounds(row), scene.DrawDistance(row))) {
                ++out.culled;
                continue;
            }

            const RenderMeshId meshId = scene.Mesh(row);
            const RenderMesh* mesh = meshes.Find(meshId);
            if (mesh == nullptr) {
                continue;
            }

            auto slot =
                RequestGeometry(scene, meshId, *mesh, geometries, surface, row, gpuRow, frame);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            if (slot.Value() == NoRayGeometry ||
                geometries.Slot(slot.Value()).state == RayGeometryState::Unusable) {
                continue;
            }

            const RayGeometry& geometry = geometries.Slot(slot.Value());
            if (auto refreshed = RefreshRow(scene, meshes, materials, geometry, row); !refreshed) {
                return refreshed;
            }

            const Row& entry = rows_[row];
            if (entry.traits.mask == 0 || entry.records.count == 0) {
                continue;
            }

            graphics::RayInstance instance;
            instance.SetId(gpuRow, static_cast<uint8>(entry.traits.mask));
            instance.SetHitGroup(entry.records.first, RayInstanceFlagsOf(entry.traits));
            const RayInstanceCandidate candidate{slot.Value(), instance.idAndMask,
                                                 instance.hitGroupOffsetAndFlags};
            if (auto pushed = candidates_.TryPushBack(candidate); !pushed) {
                return pushed;
            }
        }

        out.candidates.count = static_cast<uint32>(candidates_.Size()) - out.candidates.first;
        if (auto pushed = views_.TryPushBack(out); !pushed) {
            return pushed;
        }
    }

    return dirty_.BuildRanges(static_cast<uint32>(records_.Size()));
}

Result<uint32> RaySceneInstances::RequestGeometry(const RenderScene& scene, RenderMeshId meshId,
                                                  const RenderMesh& mesh,
                                                  RayGeometryCache& geometries,
                                                  RaySurfaceKind surface, uint32 row, uint32 gpuRow,
                                                  uint64 frame) noexcept {
    if (surface != RaySurfaceKind::Deformed) {
        return geometries.Request(meshId, mesh, frame);
    }

    Row& entry = rows_[row];
    if (entry.deformedGeneration != scene.Generation(row)) {
        // 다른 인스턴스가 쓰던 행이다. 옛 칸은 요청이 없어 캐시가 놓는다.
        entry.deformed = RayDeformedGeometryRef{};
        entry.deformedGeneration = scene.Generation(row);
    }

    return geometries.RequestDeformed(entry.deformed, meshId, mesh, row, gpuRow, frame);
}

Result<void> RaySceneInstances::RefreshRow(const RenderScene& scene, const RenderMeshTable& meshes,
                                           const RenderMaterialTable& materials,
                                           const RayGeometry& geometry, uint32 row) noexcept {
    // 마스크를 정하는 flag다.
    constexpr uint32 MaskFlags =
        RenderInstanceVisible | RenderInstanceCastShadow | RenderInstanceIndirectWhileHidden;
    Row& entry = rows_[row];
    const uint32 flags = scene.Flags(row) & MaskFlags;
    const uint32 generation = scene.Generation(row);
    const uint64 stamp = scene.MaterialStamp(row);
    if (entry.records.count == geometry.sectionCount && entry.generation == generation &&
        entry.flags == flags && entry.materialStamp == stamp &&
        entry.geometrySerial == geometry.serial) {
        return Result<void>::Success();
    }

    if (entry.records.count != geometry.sectionCount) {
        FreeRecords(entry);
        auto first = ranges_.Allocate(geometry.sectionCount);
        if (!first) {
            if (first.Error() != ErrorCode::CapacityExceeded) {
                return Result<void>::Failure(first.Error());
            }

            if (!fullReported_) {
                fullReported_ = true;
                Log::Error(LogRenderer,
                           "The ray scene holds at most {Limit} instance sections; instances "
                           "beyond that are not traced (reported once)",
                           graphics::MaxRayInstanceValue);
            }

            return Result<void>::Success();
        }

        entry.records = ElementRange{first.Value(), geometry.sectionCount};
        if (records_.Size() < ranges_.Size()) {
            if (auto sized = records_.TryResize(ranges_.Size()); !sized) {
                FreeRecords(entry);
                return sized;
            }
        }
    }

    if (auto reserved = dirty_.Reserve(geometry.sectionCount); !reserved) {
        FreeRecords(entry);
        return reserved;
    }

    const RenderMesh& mesh = *meshes.Find(geometry.mesh);
    RayInstanceTraits traits;
    uint32 triangle = geometry.firstTriangle;
    uint32 record = entry.records.first;
    uint32 firstFlags = 0;
    for (uint32 section = 0; section < static_cast<uint32>(mesh.sections.Size()); ++section) {
        const uint32 triangles = mesh.sections[section].indexCount / 3;
        if (triangles == 0) {
            continue;
        }

        const uint32 sectionFlags = RayGeometryFlagsOf(scene, materials, row, section);
        AddRaySection(sectionFlags, flags, record == entry.records.first, firstFlags, traits);
        records_[record] = shader::ShaderUint4{triangle, sectionFlags, section, 0};
        (void)dirty_.Mark(record);
        triangle += triangles;
        ++record;
    }

    entry.traits = traits;
    entry.generation = generation;
    entry.flags = flags;
    entry.materialStamp = stamp;
    entry.geometrySerial = geometry.serial;
    return Result<void>::Success();
}

void RaySceneInstances::FreeRecords(Row& row) noexcept {
    if (row.records.count != 0) {
        ranges_.Free(row.records.first, row.records.count);
    }

    const RayDeformedGeometryRef deformed = row.deformed;
    const uint32 deformedGeneration = row.deformedGeneration;
    row = Row{};
    row.deformed = deformed;
    row.deformedGeneration = deformedGeneration;
}

} // namespace rocks::render
