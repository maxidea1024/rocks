#include <Renderer/RaySceneInstances.h>

#include <Core/Math/MathUtility.h>
#include <Graphics/AccelerationStructure.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "RaySceneSections.h"

namespace rocks::render {

namespace {

// 구획이 그리는 머티리얼이다. 그리지 않는 구획은 빈 id다.
RenderMaterialId SectionMaterialOf(const RenderScene& scene, const RenderMaterialTable& materials,
                                   uint32 row, uint32 section) noexcept {
    const SectionMaterialChoice choice = scene.SectionStates(row)[section].choice;
    if (choice == SectionMaterialChoice::Own) {
        return scene.SectionMaterials(row)[section];
    }

    return choice == SectionMaterialChoice::EngineDefault ? materials.EngineDefault()
                                                          : RenderMaterialId{};
}

// 구획의 flag다. 그리지 않는 구획은 RayGeometryHidden이다.
uint32 SectionFlagsOf(const RenderScene& scene, const RenderMaterialTable& materials, uint32 row,
                      uint32 section, bool pathTraced) noexcept {
    return RayGeometryFlagsOf(materials.Find(SectionMaterialOf(scene, materials, row, section)),
                              pathTraced);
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
      opacityRefs_(allocator), hitRefs_(allocator), maskedRecords_(allocator), terrain_(allocator) {
}

Result<void> RaySceneInstances::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                       const RenderMeshTable& meshes,
                                       const RenderMaterialTable& materials,
                                       RayGeometryCache& geometries, RayOpacityCache& opacity,
                                       Span<const RaySceneViewDesc> views,
                                       const RaySceneSettings& settings, uint64 frame,
                                       RayHitBins* hitBins) noexcept {
    ++update_;
    pathTraced_ = false;
    for (const RaySceneViewDesc& view : views) {
        pathTraced_ = pathTraced_ || view.pathTraced;
    }

    maskedRecords_.Clear();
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

    terrain_.BeginUpdate(scene.Terrains(), views, records_);
    const RaySceneTerrain::Input terrain{
        scene.Id(), scene.Terrains(), materials, geometries, opacity,
        records_,   maskedRecords_,   settings,  hitBins,    frame};
    for (const RaySceneViewDesc& view : views) {
        RaySceneViewInstances out;
        out.view = view.view;
        out.origin = view.origin;
        out.candidates.first = static_cast<uint32>(candidates_.Size());
        const RayCullingView culling =
            view.pathTraced ? MakeRayKeepingView(view.origin, scene.ViewDistanceScale())
                            : MakeRayCullingView(settings, view.origin, scene.ViewDistanceScale());
        // 빌드 상한이 모자랄 때 땅이 먼저 생기게 지형을 앞에 둔다.
        uint32 sectionFlags = 0;
        if (auto added =
                terrain_.AddView(terrain, view, culling, candidates_, out.culled, sectionFlags);
            !added) {
            return added;
        }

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

            sectionFlags |= entry.sectionFlags;
            const uint32 evaluated =
                RayGeometryMasked | (pathTraced_ ? RayGeometryTranslucent : 0u);
            if ((entry.sectionFlags & evaluated) != 0 && entry.opacityUpdate != update_) {
                if (auto requested =
                        RequestOpacity(scene, meshes, materials, settings, opacity, row, gpuRow);
                    !requested) {
                    return requested;
                }
            }

            if (hitBins != nullptr && entry.hitUpdate != update_) {
                if (auto requested = RequestHits(scene, materials, *hitBins, row); !requested) {
                    return requested;
                }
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

        out.translucents = (sectionFlags & RayGeometryTranslucent) != 0;
        out.waters = (sectionFlags & RayGeometryWater) != 0;
        out.subsurfaces = (sectionFlags & RayGeometrySubsurface) != 0;
        out.candidates.count = static_cast<uint32>(candidates_.Size()) - out.candidates.first;
        if (auto pushed = views_.TryPushBack(out); !pushed) {
            return pushed;
        }
    }

    return records_.BuildRanges();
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
    // 마스크와 구획 기록을 정하는 flag다.
    constexpr uint32 RecordFlags = RenderInstanceVisible | RenderInstanceCastShadow |
                                   RenderInstanceIndirectWhileHidden | RenderInstanceNoMainPass |
                                   RenderInstanceNoDynamicIndirect | RenderInstanceNoDecals |
                                   RenderInstanceAlphaHoldout;
    Row& entry = rows_[row];
    const uint32 flags = scene.Flags(row) & RecordFlags;
    const uint32 instanceFlags =
        ((flags & RenderInstanceNoDecals) != 0 ? RayGeometryNoDecals : 0u) |
        ((flags & RenderInstanceAlphaHoldout) != 0 ? RayGeometryHoldout : 0u);
    const uint32 generation = scene.Generation(row);
    const uint64 stamp = scene.MaterialStamp(row);
    if (entry.records.count == geometry.sectionCount && entry.generation == generation &&
        entry.flags == flags && entry.materialStamp == stamp &&
        entry.geometrySerial == geometry.serial && entry.pathTraced == pathTraced_) {
        return Result<void>::Success();
    }

    auto held = records_.Resize(entry.records, geometry.sectionCount);
    if (!held || !held.Value()) {
        return held ? Result<void>::Success() : Result<void>::Failure(held.Error());
    }

    if (opacityRefs_.Size() < records_.Values().Size()) {
        const usize size = records_.Values().Size();
        if (!hitRefs_.TryResize(size) || !opacityRefs_.TryResize(size)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const RenderMesh& mesh = *meshes.Find(geometry.mesh);
    uint32 combined = 0;
    RayInstanceTraits traits;
    uint32 triangle = geometry.firstTriangle;
    uint32 record = entry.records.first;
    uint32 firstFlags = 0;
    for (uint32 section = 0; section < static_cast<uint32>(mesh.sections.Size()); ++section) {
        const uint32 triangles = mesh.sections[section].indexCount / 3;
        if (triangles == 0) {
            continue;
        }

        const uint32 sectionFlags =
            SectionFlagsOf(scene, materials, row, section, pathTraced_) | instanceFlags;
        AddRaySection(sectionFlags, flags, record == entry.records.first, firstFlags, traits);
        records_.Set(record, shader::ShaderUint4{triangle, sectionFlags, section, 0});
        opacityRefs_[record] = RayOpacityRef{};
        hitRefs_[record] = RayHitBinRef{};
        combined |= sectionFlags;
        triangle += triangles;
        ++record;
    }

    entry.traits = traits;
    entry.sectionFlags = combined;
    entry.pathTraced = pathTraced_;
    entry.generation = generation;
    entry.flags = flags;
    entry.materialStamp = stamp;
    entry.geometrySerial = geometry.serial;
    return Result<void>::Success();
}

// 마스크 구획마다, 경로 추적 view가 있으면 반투명 구획마다도 테이블을 요청하고 기록을 목록에
// 넣는다.
Result<void> RaySceneInstances::RequestOpacity(const RenderScene& scene,
                                               const RenderMeshTable& meshes,
                                               const RenderMaterialTable& materials,
                                               const RaySceneSettings& settings,
                                               RayOpacityCache& opacity, uint32 row,
                                               uint32 gpuRow) noexcept {
    Row& entry = rows_[row];
    const RenderMeshId meshId = scene.Mesh(row);
    const RenderMesh& mesh = *meshes.Find(meshId);
    for (uint32 index = 0; index < entry.records.count; ++index) {
        const uint32 record = entry.records.first + index;
        const shader::ShaderUint4 value = records_.Values()[record];
        // 투과 테이블은 그림자 광선만 읽는다.
        constexpr uint32 Shading = RayGeometryTranslucent | RayGeometryCastShadow;
        const bool transmission = pathTraced_ && (value.y & Shading) == Shading;
        if ((value.y & RayGeometryMasked) == 0 && !transmission) {
            continue;
        }

        // 이런 구획의 머티리얼은 늘 구획의 것이다(엔진 기본 머티리얼은 불투명이다).
        const uint32 section = value.z;
        const RenderMaterialId id = scene.SectionMaterials(row)[section];
        const RenderMaterial* const material = materials.Find(id);
        if (material == nullptr || !(transmission ? RayTransmissionNeeded(material->traits)
                                                  : RayOpacityNeeded(material->traits))) {
            continue;
        }

        // 껐으면 캐시가 테이블을 모두 놓았으므로 목록에만 넣어 기록의 옛 자리를 지운다.
        if (settings.opacity) {
            RayOpacityKey key{meshId, section, id};
            key.transmission = transmission;
            if (auto requested = opacity.Request(opacityRefs_[record], key,
                                                 {mesh.sections[section].indexCount / 3, gpuRow});
                !requested) {
                return requested;
            }
        }

        if (auto pushed = maskedRecords_.TryPushBack({record, opacityRefs_[record]}); !pushed) {
            return pushed;
        }
    }

    entry.opacityUpdate = update_;
    return Result<void>::Success();
}

// 구획마다 히트에서 평가할 묶음을 요청하고 번호를 기록에 적는다.
Result<void> RaySceneInstances::RequestHits(const RenderScene& scene,
                                            const RenderMaterialTable& materials,
                                            RayHitBins& hitBins, uint32 row) noexcept {
    Row& entry = rows_[row];
    if (auto reserved = records_.Reserve(entry.records.count); !reserved) {
        return reserved;
    }

    RayHitBinKey key;
    key.mesh = scene.Mesh(row);
    if (scene.Kind(row) == RenderInstanceKind::SkinnedMesh) {
        key.scene = scene.Id();
        key.row = row;
    }

    for (uint32 index = 0; index < entry.records.count; ++index) {
        const uint32 record = entry.records.first + index;
        shader::ShaderUint4 value = records_.Values()[record];
        key.section = value.z;
        key.material = SectionMaterialOf(scene, materials, row, key.section);
        const RenderMaterial* const material = materials.Find(key.material);
        uint32 bin = NoRayHitBin;
        // 반투명 구획은 경로 추적의 광선만 맞는다.
        const uint32 unseen = RayGeometryHidden | (pathTraced_ ? 0u : RayGeometryTranslucent);
        const bool hit = (value.y & unseen) == 0;
        if (hit && material != nullptr && RayHitSurfaceNeeded(material->traits)) {
            if (auto requested = hitBins.Request(hitRefs_[record], key); !requested) {
                return requested;
            }

            bin = hitBins.NumberOf(hitRefs_[record]);
        }

        const uint32 second = RayGeometryValueOf(value.y, bin);
        if (value.y != second) {
            value.y = second;
            records_.Set(record, value);
        }
    }

    entry.hitUpdate = update_;
    return Result<void>::Success();
}

Result<void> RaySceneInstances::ApplyOpacity(const RayOpacityCache& opacity) noexcept {
    if (maskedRecords_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = records_.Reserve(static_cast<uint32>(maskedRecords_.Size())); !reserved) {
        return reserved;
    }

    for (const RayMaskedRecord& masked : maskedRecords_) {
        shader::ShaderUint4 value = records_.Values()[masked.record];
        const uint32 place = opacity.PlaceOf(masked.opacity);
        if (value.w != place) {
            value.w = place;
            records_.Set(masked.record, value);
        }
    }

    return records_.BuildRanges();
}

void RaySceneInstances::FreeRecords(Row& row) noexcept {
    records_.Free(row.records);
    const RayDeformedGeometryRef deformed = row.deformed;
    const uint32 deformedGeneration = row.deformedGeneration;
    row = Row{};
    row.deformed = deformed;
    row.deformedGeneration = deformedGeneration;
}

} // namespace rocks::render
