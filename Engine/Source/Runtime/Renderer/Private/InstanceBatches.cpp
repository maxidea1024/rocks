#include <Renderer/InstanceBatches.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/BasePassDrawState.h>
#include <Renderer/GpuScene.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>

#include "RowInstances.h"

namespace rocks::render {

namespace {

// 정렬 항목이다(키 = 메시 index·generation·컬 방향·머티리얼 index·generation·section·base pass
// 표지(BatchFlag* — base pass만: decal 수신 끔 30.5절 RS7d0, contact shadow 시전 34.2절 RS10e1,
// custom depth는 스텐실 값·쓰기 방식), 같은 키 안은 장면 행 순).
struct BatchEntry {
    uint32 meshIndex = 0;
    uint32 meshGeneration = 0;
    uint32 cull = 0;
    uint32 materialIndex = 0;
    uint32 materialGeneration = 0;
    uint32 section = 0;
    uint32 passKey = 0;
    // skinned 행(38.5a절 RS12a — 정적은 NoSkinRow, 키에 들어가 skinned는 행마다 나뉜다)이다.
    uint32 skinRow = NoSkinRow;
    // 스플라인 메시인가다(정점 입력이 다르다 — 56.6절).
    uint32 splineMesh = 0;
    // 라이트맵 atlas와 UV 쌍(30.6.3절 RS7e1 — 라이트맵이 없으면 모두 0)이다.
    uint32 lightmapIndex = 0;
    uint32 lightmapGeneration = 0;
    uint32 lightmapTexCoordPair = 0;
    uint32 sceneRow = 0;
    // 그 행에서 이 묶음에 들어가는 인스턴스와 그 수다.
    InstanceFacing facing = InstanceFacing::Any;
    uint32 count = 0;
    // 그 행의 LOD 순번과, 그 LOD의 그리기 항목 목록 안 번호다(묶음 키를 다시 읽는다).
    uint32 lod = 0;
    uint32 item = 0;
    // 그 행의 첫 후보 번호(27.4절)다.
    uint32 candidate = 0;
};

// base pass 묶음 표지 bit다.
constexpr uint32 BatchFlagNoDecals = 1u << 0;
constexpr uint32 BatchFlagCastContactShadow = 1u << 1;
constexpr uint32 BatchFlagAlphaHoldout = 1u << 2;
constexpr uint32 BatchFlagSelfShadowOnly = 1u << 3;
// custom depth 묶음의 passKey 배치(51.9.5절 PP6b)다: 아래 8 bit가 스텐실 값, 그 위가 쓰기 방식이다.
constexpr uint32 BatchStencilValueMask = 0xFFu;
constexpr uint32 BatchStencilMaskShift = 8;

bool SameKey(const BatchEntry& left, const BatchEntry& right) noexcept {
    return left.meshIndex == right.meshIndex && left.meshGeneration == right.meshGeneration &&
           left.cull == right.cull && left.materialIndex == right.materialIndex &&
           left.materialGeneration == right.materialGeneration && left.section == right.section &&
           left.passKey == right.passKey && left.skinRow == right.skinRow &&
           left.splineMesh == right.splineMesh && left.lightmapIndex == right.lightmapIndex &&
           left.lightmapGeneration == right.lightmapGeneration &&
           left.lightmapTexCoordPair == right.lightmapTexCoordPair;
}

bool Before(const BatchEntry& left, const BatchEntry& right) noexcept {
    const uint32 leftKey[] = {left.meshIndex,
                              left.meshGeneration,
                              left.cull,
                              left.materialIndex,
                              left.materialGeneration,
                              left.section,
                              left.passKey,
                              left.skinRow,
                              left.splineMesh,
                              left.lightmapIndex,
                              left.lightmapGeneration,
                              left.lightmapTexCoordPair,
                              left.sceneRow,
                              left.lod};
    const uint32 rightKey[] = {right.meshIndex,
                               right.meshGeneration,
                               right.cull,
                               right.materialIndex,
                               right.materialGeneration,
                               right.section,
                               right.passKey,
                               right.skinRow,
                               right.splineMesh,
                               right.lightmapIndex,
                               right.lightmapGeneration,
                               right.lightmapTexCoordPair,
                               right.sceneRow,
                               right.lod};
    for (usize index = 0; index < sizeof(leftKey) / sizeof(leftKey[0]); ++index) {
        if (leftKey[index] != rightKey[index]) {
            return leftKey[index] < rightKey[index];
        }
    }

    return false;
}

// 그리기 passKey의 묶음 값을 채운다.
void ApplyPassKey(MeshPass pass, uint32 passKey, InstanceBatch& batch) noexcept {
    if (pass == MeshPass::CustomDepth) {
        batch.customStencilValue = static_cast<uint8>(passKey & BatchStencilValueMask);
        batch.customStencilMask = static_cast<RenderStencilMask>(passKey >> BatchStencilMaskShift);
        return;
    }

    if (pass == MeshPass::HitProxy || pass == MeshPass::HitProxyTranslucent) {
        batch.hitProxyLod = passKey;
        return;
    }

    batch.receivesDecals = (passKey & BatchFlagNoDecals) == 0;
    batch.castContactShadow = (passKey & BatchFlagCastContactShadow) != 0;
    batch.alphaHoldout = (passKey & BatchFlagAlphaHoldout) != 0;
    batch.selfShadowOnly = (passKey & BatchFlagSelfShadowOnly) != 0;
}

// 인스턴스까지 본 컬 방향이다(53.3절). 뒷면을 그리는 인스턴스는 모든 pass에서, 양면으로 그림자를
// 드리우는 인스턴스는 그림자 pass에서만 컬하지 않는다.
graphics::CullMode DrawCullOf(const RenderScene& scene, uint32 row, MeshPass pass,
                              graphics::CullMode cull) noexcept {
    const bool isShadow = pass == MeshPass::ShadowDepth || pass == MeshPass::ShadowMaterial;
    const bool bothSides = scene.DrawsBackFaces(row) ||
                           (isShadow && (scene.Flags(row) & RenderInstanceCastShadowTwoSided) != 0);
    return bothSides ? graphics::CullMode::None : cull;
}

// 행의 그리기 항목 하나를 컬 방향 part로 그리는 정렬 항목이다. key는 그 행에서 순번 lod인 LOD의
// item번째 항목이다.
BatchEntry MakeBatchEntry(const RenderScene& scene, uint32 row, const DrawItemKey& key, uint32 lod,
                          usize item, uint32 passKey, const FacingPart& part,
                          uint32 candidate) noexcept {
    const uint32 skinRow = scene.Kind(row) == RenderInstanceKind::SkinnedMesh ? row : NoSkinRow;
    const uint32 splineMesh = scene.SplineMesh(row) != nullptr ? 1u : 0u;
    return BatchEntry{key.mesh.slot.index,
                      key.mesh.slot.generation,
                      static_cast<uint32>(part.cull),
                      key.material.slot.index,
                      key.material.slot.generation,
                      key.section,
                      passKey,
                      skinRow,
                      splineMesh,
                      key.lightmapAtlas.slot.index,
                      key.lightmapAtlas.slot.generation,
                      key.lightmapTexCoordPair,
                      row,
                      part.facing,
                      part.count,
                      lod,
                      static_cast<uint32>(item),
                      candidate};
}

// entry가 첫 항목인 묶음이다. key는 그 항목의 그리기 항목이다. offset과 count는 부르는 쪽이 준다.
InstanceBatch MakeInstanceBatch(MeshPass pass, const BatchEntry& entry, const DrawItemKey& key,
                                uint32 offset, uint32 count) noexcept {
    InstanceBatch batch{pass,         key.mesh,    static_cast<graphics::CullMode>(entry.cull),
                        key.material, key.section, offset,
                        count};
    batch.skinRow = entry.skinRow;
    batch.splineMesh = entry.splineMesh != 0;
    batch.lightmapAtlas = key.lightmapAtlas;
    batch.lightmapTexCoordPair = key.lightmapTexCoordPair;
    ApplyPassKey(pass, entry.passKey, batch);
    return batch;
}

// 입자 항목 하나의 묶음이다(53.13절 — 정렬·컬링 색인은 표가 view마다 한 번 만든다). 그릴 입자가
// 없으면 count가 0이다.
Result<InstanceBatch> MakeParticleBatch(ParticleDrawTable& particles, const RenderScene& scene,
                                        const DrawItemKey& key) noexcept {
    auto range = particles.Indices(key.section, scene);
    if (!range) {
        return Result<InstanceBatch>::Failure(range.Error());
    }

    InstanceBatch batch;
    batch.pass = key.pass;
    batch.cull = key.cull;
    batch.material = key.material;
    batch.section = NoBatchSection;
    batch.offset = range.Value().start;
    batch.count = range.Value().count;
    batch.particleDraw = key.section;
    return Result<InstanceBatch>::Success(batch);
}

// 입자 묶음의 목록 항목 하나를 붙인다(27.10절). 자리가 없으면 거짓이고 그 묶음은 그리지 않는다.
// 항목의 값은 GPU Scene 행이지만 입자 셰이더는 읽지 않는다.
Result<bool> AppendParticleListEntry(uint32 gpuRow, uint32 candidate, usize maxIndices,
                                     Array<uint32>& indices, Array<uint32>& candidates,
                                     InstanceBatch& batch) noexcept {
    if (IndexRoom(indices, maxIndices) == 0) {
        return Result<bool>::Success(false);
    }

    batch.listEntry = static_cast<uint32>(indices.Size());
    if (auto pushed = indices.TryPushBack(gpuRow); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

// 늘 뽑는 반투명 항목의 후보 값이다. 후보 번호는 읽지 않는다.
constexpr uint32 AlwaysDrawnCandidate =
    InstanceCandidateFinalGroup | InstanceCandidateAlwaysSelected;

// 후보 목록에 없는 행의 번호다.
constexpr uint32 NoCandidate = 0xFFFF'FFFFu;

// 반투명 항목의 소속 비트다(27.10절). 후보 목록에 없는 행과, 깊이를 보지 않는 AfterMotionBlur
// 머티리얼은 늘 뽑는다. 판정을 Always로 고른 행은 머티리얼을 따지지 않는다.
uint32 TranslucentCandidateGroup(const RenderScene& scene, uint32 row, uint32 candidate,
                                 RenderMaterialId id, const TranslucentCullInputs& cull) noexcept {
    if (candidate == NoCandidate) {
        return AlwaysDrawnCandidate;
    }

    const RenderMaterial* material = cull.materials->Find(id);
    const bool ignoresDepth =
        material != nullptr &&
        material->traits.translucencyPass == material::TranslucencyPass::AfterMotionBlur;
    return ignoresDepth && scene.OcclusionTest(row) != RenderOcclusionTest::Always
               ? AlwaysDrawnCandidate
               : InstanceCandidateFinalGroup;
}

// primitive 자체가 움직였는가다.
bool IsPrimitiveMoving(const RenderScene& scene, uint32 row) noexcept {
    const Mat4d& current = scene.LocalToWorld(row);
    const Mat4d& previous = scene.PreviousLocalToWorld(row);
    for (int index = 0; index < 16; ++index) {
        if (math::Abs(current.m[index] - previous.m[index]) > VelocityMoveTolerance) {
            return true;
        }
    }

    return false;
}

} // namespace

bool IsInstanceMoving(const RenderScene& scene, uint32 row) noexcept {
    // 이번 프레임에 pose가 바뀐 skinned 행(38.5b절 RS12b)과 곡선이 바뀐 스플라인 메시(56.4절)도
    // 움직인다. 입자는 늘 움직인다.
    if (scene.Kind(row) == RenderInstanceKind::Particles || scene.IsSkinMoving(row) ||
        scene.IsSplineMeshMoving(row)) {
        return true;
    }

    const RenderInstanceGroup* group = scene.InstanceGroup(row);
    return IsPrimitiveMoving(scene, row) || (group != nullptr && group->HasMoving());
}

bool HasInstanceVelocity(const RenderScene& scene, uint32 row) noexcept {
    return scene.WorldOffsetWritesVelocity(row) || scene.HasPixelAnimation(row) ||
           IsInstanceMoving(scene, row);
}

bool EveryInstanceHasVelocity(const RenderScene& scene, uint32 row) noexcept {
    return scene.InstanceGroup(row) == nullptr
               ? HasInstanceVelocity(scene, row)
               : scene.WorldOffsetWritesVelocity(row) || scene.HasPixelAnimation(row) ||
                     IsPrimitiveMoving(scene, row);
}

Result<uint32> AppendTranslucentBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                        const DrawRows& rows, MeshPass pass,
                                        const Vec3d& cameraLocation, usize maxIndices,
                                        Allocator& scratch, Array<uint32>& indices,
                                        Array<InstanceBatch>& batches, Array<uint32>* candidates,
                                        uint32 hiddenFlags, ParticleDrawTable* particles,
                                        bool castersOnly, const TerrainBatchSource& terrain,
                                        const TranslucentCullInputs& cull) noexcept {
    ROCKS_ASSERT(cull.candidateRows == nullptr || cull.materials != nullptr);
    // 정렬 항목(우선순위 오름차순, 거리 내림차순)이다. 지형이면 row는 지형 행, item은 terrain.items
    // 번호다.
    struct TranslucentEntry {
        int32 priority = 0;
        double distance = 0.0;
        uint32 row = 0;
        // 지형의 GPU 행이다(다른 행은 RowInstances가 준다).
        uint32 gpuRow = 0;
        // LOD 순번과 그 LOD의 항목 번호다.
        uint32 lod = 0;
        uint32 item = 0;
        bool terrain = false;
        // 이 행의 첫 후보 번호다.
        uint32 candidate = NoCandidate;
    };

    Array<TranslucentEntry> entries(scratch);
    const auto add = [&entries](const TranslucentEntry& entry) noexcept {
        return entries.TryPushBack(entry);
    };
    // 후보 행은 rows에서 몇 행을 뺀 같은 순서의 목록이라 나란히 훑는다. 그리지 않는 행도 센다.
    usize candidatePosition = 0;
    uint32 nextCandidate = 0;
    for (const uint32 row : rows.rows) {
        uint32 candidate = NoCandidate;
        if (cull.candidateRows != nullptr && candidatePosition < cull.candidateRows->rows.Size() &&
            cull.candidateRows->rows[candidatePosition] == row) {
            candidate = nextCandidate;
            nextCandidate += CandidatesOfRow(scene, cull.candidateRows->instances, row);
            ++candidatePosition;
        }

        if ((scene.Flags(row) & hiddenFlags) != 0 ||
            !RowInstances(scene, gpuScene, rows.instances, row, 0, false).HasRows()) {
            continue;
        }

        const bool particleRow = scene.Kind(row) == RenderInstanceKind::Particles;
        const Vec3d offset = scene.WorldBounds(row).origin - cameraLocation;
        const double distance =
            math::Sqrt(Dot(offset, offset)) + scene.TranslucencySortDistanceOffset(row);
        for (RowLods lods(rows, row); !lods.IsDone(); lods.Next()) {
            const uint32 order = lods.Current().order;
            const Span<const DrawItemKey> items = scene.LodDrawItems(row, order);
            const Span<const RenderScene::SectionState> states = scene.LodSectionStates(row, order);
            for (usize item = 0; item < items.Size(); ++item) {
                if (items[item].pass != pass || (particleRow && particles == nullptr)) {
                    continue;
                }

                const uint32 section = items[item].section;
                if (castersOnly && !(particleRow ? particles->Draws()[section].castShadow
                                                 : states[section].CastsShadow())) {
                    continue;
                }

                if (auto added =
                        add(TranslucentEntry{scene.TranslucencySortPriority(row), distance, row, 0,
                                             order, static_cast<uint32>(item), false, candidate});
                    !added) {
                    return Result<uint32>::Failure(added.Error());
                }
            }
        }
    }

    for (usize item = 0; terrain.table != nullptr && item < terrain.items.Size(); ++item) {
        if (terrain.items[item].pass != pass) {
            continue;
        }

        const uint32 row = terrain.items[item].row;
        const TerrainRenderDesc& desc = terrain.table->Desc(row);
        const Vec3d offset = desc.bounds.origin - cameraLocation;
        if (auto added = add(TranslucentEntry{desc.translucencySortPriority, offset.Length(), row,
                                              terrain.table->GpuRow(row), 0,
                                              static_cast<uint32>(item), true});
            !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    entries.Sort([](const TranslucentEntry& left, const TranslucentEntry& right) noexcept {
        if (left.priority != right.priority) {
            return left.priority < right.priority;
        }

        if (left.distance != right.distance) {
            return left.distance > right.distance;
        }

        if (left.terrain != right.terrain) {
            return !left.terrain;
        }

        if (left.row != right.row) {
            return left.row < right.row;
        }

        return left.lod != right.lod ? left.lod < right.lod : left.item < right.item;
    });

    uint32 undrawn = 0;
    for (const TranslucentEntry& entry : entries) {
        if (!entry.terrain && scene.Kind(entry.row) == RenderInstanceKind::Particles) {
            auto made =
                MakeParticleBatch(*particles, scene, scene.DrawItems(entry.row)[entry.item]);
            if (!made) {
                return Result<uint32>::Failure(made.Error());
            }

            InstanceBatch& batch = made.Value();
            batch.cameraToBounds = scene.WorldBounds(entry.row).origin - cameraLocation;
            batch.alphaHoldout = (scene.Flags(entry.row) & RenderInstanceAlphaHoldout) != 0;
            if (batch.count == 0) {
                continue;
            }

            if (candidates != nullptr && cull.candidateRows != nullptr) {
                const uint32 group = TranslucentCandidateGroup(scene, entry.row, entry.candidate,
                                                               batch.material, cull);
                const uint32 number = entry.candidate == NoCandidate ? 0u : entry.candidate;
                auto listed = AppendParticleListEntry(gpuScene.GpuRowOf(entry.row),
                                                      (number & InstanceCandidateIndexMask) | group,
                                                      maxIndices, indices, *candidates, batch);
                if (!listed) {
                    return Result<uint32>::Failure(listed.Error());
                }

                if (!listed.Value()) {
                    ++undrawn;
                    continue;
                }
            }

            if (auto pushed = batches.TryPushBack(batch); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }

            continue;
        }

        if (entry.terrain) {
            if (IndexRoom(indices, maxIndices) == 0) {
                ++undrawn;
                continue;
            }

            const TerrainDrawItem& item = terrain.items[entry.item];
            InstanceBatch batch;
            batch.pass = pass;
            batch.offset = static_cast<uint32>(indices.Size());
            batch.count = 1;
            batch.cull = item.cull;
            batch.material = item.material;
            batch.terrainRow = item.row;
            batch.terrainLod = item.lod;
            batch.terrainLodBlock = terrain.lodBlock;
            batch.terrainWireframe = item.wireframe;
            batch.cameraToBounds = terrain.table->Desc(item.row).bounds.origin - cameraLocation;
            Result<void> pushed = batches.TryPushBack(batch);
            if (pushed) {
                pushed = indices.TryPushBack(entry.gpuRow);
            }

            if (pushed && candidates != nullptr) {
                pushed = candidates->TryPushBack(AlwaysDrawnCandidate);
            }

            if (!pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }

            continue;
        }

        const DrawItemKey& key = scene.LodDrawItems(entry.row, entry.lod)[entry.item];
        const uint32 group =
            TranslucentCandidateGroup(scene, entry.row, entry.candidate, key.material, cull);
        const RowInstances drawn(scene, gpuScene, rows.instances, entry.row,
                                 entry.candidate == NoCandidate ? 0u : entry.candidate, false,
                                 RowLods(rows, entry.row).Lod(entry.lod));
        const FacingParts parts = SplitFacing(drawn, DrawCullOf(scene, entry.row, pass, key.cull));
        for (const FacingPart& part : parts.View()) {
            const uint32 count = math::Min(part.count, IndexRoom(indices, maxIndices));
            undrawn += part.count - count;
            if (count == 0) {
                continue;
            }

            InstanceBatch batch;
            batch.pass = pass;
            batch.offset = static_cast<uint32>(indices.Size());
            batch.count = count;
            batch.mesh = key.mesh;
            batch.cull = part.cull;
            batch.material = key.material;
            batch.section = key.section;
            batch.lightmapAtlas = key.lightmapAtlas;
            batch.lightmapTexCoordPair = key.lightmapTexCoordPair;
            batch.cameraToBounds = scene.WorldBounds(entry.row).origin - cameraLocation;
            batch.skinRow =
                scene.Kind(entry.row) == RenderInstanceKind::SkinnedMesh ? entry.row : NoSkinRow;
            batch.splineMesh = scene.SplineMesh(entry.row) != nullptr;
            // 반투명 holdout(46.7절 HO4)은 행마다 묶음이라 플래그를 그대로 싣는다.
            batch.alphaHoldout = (scene.Flags(entry.row) & RenderInstanceAlphaHoldout) != 0;
            Result<void> appended = batches.TryPushBack(batch);
            if (appended) {
                appended = drawn.Append(part.facing, count, group, indices, candidates);
            }

            if (!appended) {
                return Result<uint32>::Failure(appended.Error());
            }
        }
    }

    return Result<uint32>::Success(undrawn);
}

Result<uint32> AppendInstanceBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                     const DrawRows& rows, MeshPass pass, usize maxIndices,
                                     Allocator& scratch, Array<uint32>& indices,
                                     Array<InstanceBatch>& batches, bool movingOnly,
                                     Array<uint32>* candidates, uint32 candidateGroup,
                                     const InstanceScreenSizeLimit* sizeLimit, uint32 hiddenFlags,
                                     ParticleDrawTable* particles, uint32 skippedSectionStates,
                                     bool indirectMeshes) noexcept {
    // 간접 메시에는 LOD가 없다.
    ROCKS_ASSERT(!indirectMeshes ||
                 (pass == MeshPass::BasePass && skippedSectionStates == 0 && rows.lods == nullptr));
    const auto itemsOf = [&scene, indirectMeshes](uint32 row, uint32 order) noexcept {
        return indirectMeshes ? scene.IndirectDrawItems(row) : scene.LodDrawItems(row, order);
    };
    Array<BatchEntry> entries(scratch);
    uint32 undrawn = 0;
    uint32 nextCandidate = 0;
    for (const uint32 row : rows.rows) {
        // 그리지 않는 행도 번호를 갖는다(후보 목록을 올리는 쪽과 같은 순서다).
        const uint32 candidate = nextCandidate;
        nextCandidate += CandidatesOfRow(scene, rows.instances, row);
        if (!RowInstances(scene, gpuScene, rows.instances, row, candidate, movingOnly).HasRows() ||
            (scene.Flags(row) & hiddenFlags) != 0) {
            continue;
        }

        if (sizeLimit != nullptr) {
            const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
            if (ComputeBoundsScreenRadiusSquared(bounds.origin, bounds.sphereRadius,
                                                 sizeLimit->viewOrigin, sizeLimit->viewToClip) <
                sizeLimit->minScreenRadiusSquared) {
                continue;
            }
        }

        // 입자 항목의 section은 그리기 번호다. 섹션 상태가 없다.
        const uint32 skippedStates =
            scene.Kind(row) == RenderInstanceKind::Particles ? 0u : skippedSectionStates;
        for (RowLods lods(rows, row); !lods.IsDone(); lods.Next()) {
            const uint32 order = lods.Current().order;
            const RowInstances drawn(scene, gpuScene, rows.instances, row, candidate, movingOnly,
                                     lods.Current());
            FacingSplitter splitter(drawn);
            const Span<const DrawItemKey> items = itemsOf(row, order);
            for (usize item = 0; item < items.Size(); ++item) {
                const DrawItemKey& key = items[item];
                if (key.pass != pass ||
                    (skippedStates != 0 && (scene.LodSectionStates(row, order)[key.section].flags &
                                            skippedStates) != 0)) {
                    continue;
                }

                // decal 수신은 base pass만 나눈다(스텐실 기준 값이 그리기마다 하나 — UE도
                // primitive마다 스텐실 기준 값, BasePassRendering.cpp:1856–1888). flag는 묶을 때
                // 읽는다(갱신에 draw item을 다시 만들지 않는다). contact shadow 시전(34.2절 RS10e1
                // — UE proxy CastShadow ∧ bCastContactShadow)도 base pass만 나눈다(그리기마다
                // GBuffer per-object 값 하나). holdout(46.5절 HO2)은 base pass·하늘(53.2절)과 물
                // pass(46.8절 HO5 — UE 물도 불투명 base pass다)만 나눈다(그리기 flag 하나).
                const uint32 instanceFlags = scene.Flags(row);
                uint32 passKey = 0;
                if (pass == MeshPass::BasePass) {
                    const BasePassDrawState state = BasePassDrawStateOf(instanceFlags);
                    passKey |= state.receivesDecals ? 0u : BatchFlagNoDecals;
                    passKey |= state.castContactShadow ? BatchFlagCastContactShadow : 0u;
                    // 자기 전용 그림자를 받는 표지(53.3절)도 그리기마다 하나다.
                    passKey |= state.selfShadowOnly ? BatchFlagSelfShadowOnly : 0u;
                }

                const graphics::CullMode cull = DrawCullOf(scene, row, pass, key.cull);

                if (pass == MeshPass::BasePass || pass == MeshPass::Sky ||
                    pass == MeshPass::SingleLayerWater) {
                    passKey |= (instanceFlags & RenderInstanceAlphaHoldout) != 0
                                   ? BatchFlagAlphaHoldout
                                   : 0u;
                }

                // 스텐실 기준 값은 그리기마다, 쓰기 방식은 파이프라인마다 하나다(51.9.5절 PP6b).
                if (pass == MeshPass::CustomDepth) {
                    const RenderCustomDepthDesc& customDepth = scene.CustomDepth(row);
                    passKey =
                        customDepth.stencilValue |
                        (static_cast<uint32>(customDepth.stencilMask) << BatchStencilMaskShift);
                }

                // LOD를 고른 행은 어느 LOD의 섹션인지도 내보낸다(49.10절).
                if ((pass == MeshPass::HitProxy || pass == MeshPass::HitProxyTranslucent) &&
                    lods.IsSelected()) {
                    passKey = scene.InstanceLods().Lods(row)[order].lod + 1u;
                }

                // 입자(53.13절)는 묶음마다 그리기 하나다. 간추리는 pass면 목록에 항목 하나를 둔다.
                if (scene.Kind(row) == RenderInstanceKind::Particles) {
                    if (particles == nullptr) {
                        continue;
                    }

                    DrawItemKey particleKey = key;
                    particleKey.cull = cull;
                    auto made = MakeParticleBatch(*particles, scene, particleKey);
                    if (!made) {
                        return Result<uint32>::Failure(made.Error());
                    }

                    InstanceBatch& batch = made.Value();
                    ApplyPassKey(pass, passKey, batch);
                    if (batch.count == 0) {
                        continue;
                    }

                    if (candidates != nullptr && candidateGroup != InstanceCandidateUnculledGroup) {
                        auto listed = AppendParticleListEntry(
                            gpuScene.GpuRowOf(row),
                            (candidate & InstanceCandidateIndexMask) | candidateGroup, maxIndices,
                            indices, *candidates, batch);
                        if (!listed) {
                            return Result<uint32>::Failure(listed.Error());
                        }

                        if (!listed.Value()) {
                            ++undrawn;
                            continue;
                        }
                    }

                    if (auto pushed = batches.TryPushBack(batch); !pushed) {
                        return Result<uint32>::Failure(pushed.Error());
                    }

                    continue;
                }

                const FacingParts parts = splitter.Split(cull);
                for (const FacingPart& part : parts.View()) {
                    if (auto pushed = entries.TryPushBack(
                            MakeBatchEntry(scene, row, key, order, item, passKey, part, candidate));
                        !pushed) {
                        return Result<uint32>::Failure(pushed.Error());
                    }
                }
            }
        }
    }

    entries.Sort([](const BatchEntry& left, const BatchEntry& right) noexcept {
        return Before(left, right);
    });

    usize begin = 0;
    while (begin < entries.Size()) {
        usize end = begin;
        uint32 total = 0;
        while (end < entries.Size() && SameKey(entries[begin], entries[end])) {
            total += entries[end++].count;
        }

        uint32 left = math::Min(total, IndexRoom(indices, maxIndices));
        undrawn += total - left;
        if (left == 0) {
            begin = end;
            continue;
        }

        const BatchEntry& first = entries[begin];
        const DrawItemKey& key = itemsOf(first.sceneRow, first.lod)[first.item];
        if (auto pushed = batches.TryPushBack(
                MakeInstanceBatch(pass, first, key, static_cast<uint32>(indices.Size()), left));
            !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        for (usize index = begin; index < end && left != 0; ++index) {
            const BatchEntry& entry = entries[index];
            const RowInstances drawn(scene, gpuScene, rows.instances, entry.sceneRow,
                                     entry.candidate, movingOnly,
                                     RowLods(rows, entry.sceneRow).Lod(entry.lod));
            const uint32 count = math::Min(left, entry.count);
            if (auto appended =
                    drawn.Append(entry.facing, count, candidateGroup, indices, candidates);
                !appended) {
                return Result<uint32>::Failure(appended.Error());
            }

            left -= count;
        }

        begin = end;
    }

    return Result<uint32>::Success(undrawn);
}

Result<void> BuildShadowRowDraws(const RenderScene& scene, Span<ShadowRowDraws> rows,
                                 Allocator& scratch, Array<InstanceBatch>& draws,
                                 Array<uint32>& lists) noexcept {
    // 행 하나가 쓰는 그리기 하나다.
    struct Use {
        uint32 row = 0;
        InstanceFacing facing = InstanceFacing::Any;
        uint32 draw = 0;
    };

    draws.Clear();
    lists.Clear();
    for (ShadowRowDraws& row : rows) {
        row.uprightDraws = {};
        row.mirroredDraws = {};
    }

    Array<BatchEntry> entries(scratch);
    Array<Use> uses(scratch);
    static constexpr MeshPass Passes[] = {MeshPass::ShadowDepth, MeshPass::ShadowMaterial};
    for (const MeshPass pass : Passes) {
        entries.Clear();
        for (usize index = 0; index < rows.Size(); ++index) {
            const uint32 row = rows[index].row;
            // 입자는 GPU Scene의 행으로 그리지 않는다.
            if (scene.Kind(row) == RenderInstanceKind::Particles) {
                continue;
            }

            const uint32 lod = rows[index].lod;
            const Span<const DrawItemKey> items = scene.LodDrawItems(row, lod);
            for (usize item = 0; item < items.Size(); ++item) {
                const DrawItemKey& key = items[item];
                if (key.pass != pass) {
                    continue;
                }

                const graphics::CullMode cull = DrawCullOf(scene, row, pass, key.cull);
                FacingParts parts;
                if (cull == graphics::CullMode::None) {
                    parts.Add(FacingPart{InstanceFacing::Any, cull, 1});
                } else {
                    parts.Add(FacingPart{InstanceFacing::Upright, cull, rows[index].upright});
                    parts.Add(FacingPart{InstanceFacing::Mirrored, FlippedCull(cull),
                                         rows[index].mirrored});
                }

                for (const FacingPart& part : parts.View()) {
                    if (auto pushed = entries.TryPushBack(MakeBatchEntry(
                            scene, row, key, lod, item, 0, part, static_cast<uint32>(index)));
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }

        entries.Sort([](const BatchEntry& left, const BatchEntry& right) noexcept {
            return Before(left, right);
        });
        for (usize index = 0; index < entries.Size(); ++index) {
            const BatchEntry& entry = entries[index];
            if (index == 0 || !SameKey(entries[index - 1], entry)) {
                const DrawItemKey& key = scene.LodDrawItems(entry.sceneRow, entry.lod)[entry.item];
                if (auto pushed = draws.TryPushBack(MakeInstanceBatch(pass, entry, key, 0, 0));
                    !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = uses.TryPushBack(
                    Use{entry.candidate, entry.facing, static_cast<uint32>(draws.Size()) - 1});
                !pushed) {
                return pushed;
            }
        }
    }

    // 행마다 몇 개를 쓰는지 세고, 자리를 정하고, 채운다.
    const auto forEachList = [&](const Use& use, auto&& body) noexcept {
        ShadowRowDraws& row = rows[use.row];
        if (use.facing != InstanceFacing::Mirrored && row.upright != 0) {
            body(row.uprightDraws, use.draw);
        }

        if (use.facing != InstanceFacing::Upright && row.mirrored != 0) {
            body(row.mirroredDraws, use.draw);
        }
    };
    uint32 total = 0;
    for (const Use& use : uses) {
        forEachList(use, [&](ElementRange& list, uint32) noexcept {
            ++list.count;
            ++total;
        });
    }

    if (auto sized = lists.TryResize(total); !sized) {
        return sized;
    }

    uint32 first = 0;
    const auto place = [&first](ElementRange& list) noexcept {
        list.first = first;
        first += list.count;
        list.count = 0;
    };
    for (ShadowRowDraws& row : rows) {
        place(row.uprightDraws);
        place(row.mirroredDraws);
    }

    for (const Use& use : uses) {
        forEachList(use, [&](ElementRange& list, uint32 draw) noexcept {
            lists[list.first + list.count++] = draw;
        });
    }

    return Result<void>::Success();
}

Result<ElementRange> AppendParticleShadowDraws(const RenderScene& scene,
                                               ParticleDrawTable& particles, uint32 row,
                                               Array<InstanceBatch>& draws,
                                               Array<uint32>& lists) noexcept {
    ElementRange range;
    range.first = static_cast<uint32>(lists.Size());
    for (const DrawItemKey& key : scene.DrawItems(row)) {
        if (key.pass != MeshPass::ShadowDepth && key.pass != MeshPass::ShadowMaterial) {
            continue;
        }

        auto batch = MakeParticleBatch(particles, scene, key);
        if (!batch) {
            return Result<ElementRange>::Failure(batch.Error());
        }

        if (batch.Value().count == 0) {
            continue;
        }

        auto pushed = lists.TryPushBack(static_cast<uint32>(draws.Size()));
        if (pushed) {
            pushed = draws.TryPushBack(batch.Value());
        }

        if (!pushed) {
            return Result<ElementRange>::Failure(pushed.Error());
        }

        ++range.count;
    }

    return Result<ElementRange>::Success(range);
}

} // namespace rocks::render
