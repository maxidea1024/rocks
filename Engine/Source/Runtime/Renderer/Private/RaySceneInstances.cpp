#include <Renderer/RaySceneInstances.h>

#include <Base/InitializerList.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/AccelerationStructure.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <Platform/Memory.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SplineMeshValues.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>
#include <Shared/SplineMeshLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayGroupCulling.h"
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
    const RenderScene::SectionState& state = scene.SectionStates(row)[section];
    return RaySectionFlagsOf(
        RayGeometryFlagsOf(materials.Find(SectionMaterialOf(scene, materials, row, section)),
                           pathTraced),
        state.IsInRayScene(), state.CastsShadow());
}

// 정적 메시나 스플라인 메시 행의 켜진 WPO를 평가하는가다: 설정이 평가이고 어느 view에서든 가깝다.
bool EvaluatesRayWorldOffset(const RenderScene& scene, uint32 row,
                             Span<const RaySceneViewDesc> views,
                             const RaySceneSettings& settings) noexcept {
    if (!scene.RayWorldOffsetActive(row) || settings.worldOffset != RayWorldOffsetMode::Evaluate) {
        return false;
    }

    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    const double reach = settings.worldOffsetRadius + bounds.sphereRadius;
    bool close = settings.worldOffsetRadius == 0.0;
    for (const RaySceneViewDesc& view : views) {
        close = close || (bounds.origin - view.origin).LengthSquared() <= math::Square(reach);
    }

    return close;
}

// 셰이더가 읽는 곡선 값의 해시다. 0이 아니다.
uint64 SplineStampOf(const RenderSplineMeshDesc& spline) noexcept {
    shader::ShaderFloat4 values[SplineMeshFloat4Count];
    PackSplineMesh(spline, values);
    uint64 hash = 0;
    for (const shader::ShaderFloat4& value : values) {
        for (const float component : {value.x, value.y, value.z, value.w}) {
            hash = HashCombine(hash, platform::BitCast<uint32>(component));
        }
    }

    return hash != 0 ? hash : 1;
}

// 움직이는 표면의 모양이다(4.7·4.10절).
RayDeformShape DeformShapeOf(const RenderScene& scene, uint32 row,
                             Span<const RaySceneViewDesc> views,
                             const RaySceneSettings& settings) noexcept {
    RayDeformShape shape;
    const RenderSplineMeshDesc* const spline = scene.SplineMesh(row);
    if (spline != nullptr) {
        shape.mirrored = IsSplineMeshStartMirrored(*spline);
        if (!EvaluatesRayWorldOffset(scene, row, views, settings)) {
            shape.worldOffset = false;
            shape.stamp = SplineStampOf(*spline);
        }
    }

    return shape;
}

} // namespace

RaySurfaceKind RaySurfaceOf(const RenderScene& scene, uint32 row,
                            Span<const RaySceneViewDesc> views,
                            const RaySceneSettings& settings) noexcept {
    // 광선 추적에서 뺀 것과, 지형을 대신 그리는 Polyte 메시다(4.11절).
    constexpr uint32 Untraced = RenderInstanceNoRayTracing | RenderInstancePolyteOnly;
    if ((scene.Flags(row) & Untraced) != 0) {
        return RaySurfaceKind::None;
    }

    const RenderInstanceKind kind = scene.Kind(row);
    if (kind == RenderInstanceKind::SkinnedMesh) {
        return settings.skinnedMeshes ? RaySurfaceKind::Deformed : RaySurfaceKind::None;
    }

    if (kind == RenderInstanceKind::InstancedStaticMesh) {
        // 묶음의 WPO는 평가하지 않는다(RYD201).
        return settings.instancedMeshes ? RaySurfaceKind::Shared : RaySurfaceKind::None;
    }

    const bool spline = kind == RenderInstanceKind::SplineMesh;
    if (!spline && kind != RenderInstanceKind::StaticMesh) {
        return RaySurfaceKind::None;
    }

    if (spline && !settings.splineMeshes) {
        return RaySurfaceKind::None;
    }

    if (scene.RayWorldOffsetActive(row) && settings.worldOffset == RayWorldOffsetMode::Exclude) {
        return RaySurfaceKind::None;
    }

    return spline || EvaluatesRayWorldOffset(scene, row, views, settings) ? RaySurfaceKind::Deformed
                                                                          : RaySurfaceKind::Shared;
}

RaySceneInstances::RaySceneInstances(Allocator& allocator) noexcept
    : rows_(allocator), views_(allocator), candidates_(allocator), records_(allocator),
      opacityRefs_(allocator), hitRefs_(allocator), maskedRecords_(allocator),
      pickedRows_(allocator), terrain_(allocator) {
}

Result<void> RaySceneInstances::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                       const RenderMeshTable& meshes,
                                       const RenderMaterialTable& materials,
                                       RayGeometryCache& geometries, RayOpacityCache& opacity,
                                       Span<const RaySceneViewDesc> views,
                                       const RaySceneSettings& settings, uint64 frame,
                                       RayHitBins* hitBins) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.RaySceneInstances");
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

    terrain_.BeginUpdate(scene.Terrains(), views, records_, frame);
    const RaySceneTerrain::Input terrain{scene.Id(),
                                         scene.Terrains(),
                                         scene.TerrainVirtualTextures().Rows(),
                                         materials,
                                         geometries,
                                         opacity,
                                         records_,
                                         maskedRecords_,
                                         settings,
                                         hitBins,
                                         frame};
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

            const RenderMeshId meshId = scene.Mesh(row);
            const RenderMesh* mesh = meshes.Find(meshId);
            if (mesh == nullptr) {
                continue;
            }

            if (auto picked = PickRows(scene, gpuScene, *mesh, culling, row, out.culled); !picked) {
                return picked;
            }

            if (pickedRows_.IsEmpty()) {
                continue;
            }

            const uint32 gpuRow = pickedRows_[0];
            const RayDeformShape shape = DeformShapeOf(scene, row, views, settings);
            auto slot = RequestGeometry(scene, meshId, *mesh, geometries, surface, shape, row,
                                        gpuRow, frame);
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

            // 다른 view가 보이라고 해서 장면에 남은 물체는 화면에서 나간 광선에만 보이지 않는다.
            // 그림자와 간접 조명은 view마다 나누지 않는다(Docs/Design/VirtualTexture 8.2절 6).
            const bool offScreen =
                !view.showVirtualTexturePrimitives && scene.VirtualTextureRows().HidesPerView(row);
            const uint32 mask = entry.traits.mask & ~(offScreen ? uint32{RayMaskCamera} : 0u);
            if (mask == 0) {
                continue;
            }

            if (geometry.state == RayGeometryState::Built) {
                rows_[row].tracedUpdate = update_;
                rows_[row].tracedGpuRow = gpuRow;
            }

            for (const uint32 instanceRow : pickedRows_) {
                graphics::RayInstance instance;
                instance.SetId(instanceRow, static_cast<uint8>(mask));
                instance.SetHitGroup(entry.records.first, RayInstanceFlagsOf(entry.traits));
                const RayInstanceCandidate candidate{slot.Value(), instance.idAndMask,
                                                     instance.hitGroupOffsetAndFlags};
                if (auto pushed = candidates_.TryPushBack(candidate); !pushed) {
                    return pushed;
                }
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

// 이 view의 장면에 넣을 GPU Scene 행을 pickedRows_에 담는다. 묶음이 아니면 하나 이하다.
Result<void> RaySceneInstances::PickRows(const RenderScene& scene, const GpuScene& gpuScene,
                                         const RenderMesh& mesh, const RayCullingView& culling,
                                         uint32 row, uint32& culled) noexcept {
    pickedRows_.Clear();
    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    const RenderInstanceGroup* const group = scene.InstanceGroup(row);
    if (group != nullptr) {
        if (!IsWithinDrawDistance(bounds.origin - culling.origin, scene.DrawDistance(row),
                                  culling.drawDistanceScale)) {
            culled += group->LiveCount();
            return Result<void>::Success();
        }

        ROCKS_TRACE_CPU_SCOPE("Renderer.RayGroupRows");
        return PickRayGroupRows(*group, mesh.bounds, scene.LocalToWorld(row), culling,
                                gpuScene.GroupRowsOf(row), pickedRows_, culled);
    }

    const uint32 gpuRow = gpuScene.GpuRowOf(row);
    if (gpuRow == NoGpuSceneRow || gpuRow > graphics::MaxRayInstanceValue) {
        return Result<void>::Success();
    }

    if (IsRayInstanceCulled(culling, bounds, scene.DrawDistance(row))) {
        ++culled;
        return Result<void>::Success();
    }

    return pickedRows_.TryPushBack(gpuRow);
}

Result<uint32> RaySceneInstances::RequestGeometry(const RenderScene& scene, RenderMeshId meshId,
                                                  const RenderMesh& mesh,
                                                  RayGeometryCache& geometries,
                                                  RaySurfaceKind surface,
                                                  const RayDeformShape& shape, uint32 row,
                                                  uint32 gpuRow, uint64 frame) noexcept {
    if (surface != RaySurfaceKind::Deformed) {
        return geometries.Request(meshId, mesh, frame);
    }

    Row& entry = rows_[row];
    if (entry.deformedGeneration != scene.Generation(row)) {
        // 다른 인스턴스가 쓰던 행이다. 옛 칸은 요청이 없어 캐시가 놓는다.
        entry.deformed = RayDeformedGeometryRef{};
        entry.deformedGeneration = scene.Generation(row);
    }

    return geometries.RequestDeformed(entry.deformed, meshId, mesh, row, gpuRow, frame, shape);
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
        // 곡선은 구획 기록을 바꾸지 않고도 거울상이 될 수 있다.
        entry.traits.mirrored = geometry.mirrored;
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

    traits.mirrored = geometry.mirrored;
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
        // 테이블이 필요한 구획의 머티리얼은 늘 구획의 것이다(엔진 기본 머티리얼은 불투명이다).
        const uint32 section = value.z;
        const RenderMaterialId id = scene.SectionMaterials(row)[section];
        const RayOpacityUse use = RayOpacityUseOf(value.y, materials.Find(id), pathTraced_);
        if (use == RayOpacityUse::None) {
            continue;
        }

        // 껐으면 캐시가 테이블을 모두 놓았으므로 목록에만 넣어 기록의 옛 자리를 지운다.
        if (settings.opacity) {
            RayOpacityKey key{meshId, section, id};
            key.transmission = use == RayOpacityUse::Transmission;
            const RenderMaterial* const material = materials.Find(id);
            if (material != nullptr && material->artifact != nullptr &&
                !material->artifact->collections.IsEmpty()) {
                key.scene = scene.Id();
            }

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

    key.splineMesh = scene.Kind(row) == RenderInstanceKind::SplineMesh;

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

// 메시의 테이블은 장면이 함께 쓴다. 고른 구획의 차례와 범위는 다른 view의 카메라에도 따르므로,
// 늘기만 하는 번호의 가장 큰 값만 본다. 지형의 테이블은 view의 것이라 그 view의 지문에만 섞는다.
// 그러지 않으면 다른 view가 움직일 때마다 멈춰 있는 경로 추적 view가 누적을 다시 시작한다.
void RaySceneInstances::UpdateOpacityContents(const RayOpacityCache& opacity) noexcept {
    for (RaySceneViewInstances& view : views_) {
        view.opacityContents = 0;
    }

    for (const RayMaskedRecord& masked : maskedRecords_) {
        const RayOpacitySlot* const table = opacity.FindReady(masked.opacity);
        if (table == nullptr) {
            continue;
        }

        if (table->key.view.IsNull()) {
            meshTexturesSerial_ = math::Max(meshTexturesSerial_, table->texturesSerial);
            continue;
        }

        for (RaySceneViewInstances& view : views_) {
            if (view.view == table->key.view) {
                view.opacityContents = HashCombine(
                    HashCombine(view.opacityContents, table->readyStamp), table->texturesSerial);
            }
        }
    }

    for (RaySceneViewInstances& view : views_) {
        view.opacityContents = HashCombine(view.opacityContents, meshTexturesSerial_);
    }
}

Result<void> RaySceneInstances::ApplyOpacity(const RayOpacityCache& opacity) noexcept {
    UpdateOpacityContents(opacity);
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
