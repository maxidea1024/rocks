#include <Renderer/InstanceBatches.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/BasePassDrawState.h>
#include <Renderer/GpuScene.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>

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
    // 라이트맵 atlas와 UV 쌍(30.6.3절 RS7e1 — 라이트맵이 없으면 모두 0)이다.
    uint32 lightmapIndex = 0;
    uint32 lightmapGeneration = 0;
    uint32 lightmapTexCoordPair = 0;
    uint32 sceneRow = 0;
    uint32 gpuRow = 0;
    // 그 행 그리기 항목 목록 안 번호다(묶음 키를 다시 읽는다).
    uint32 item = 0;
    // visibleRows 안 번호(후보 번호 — 27.4절)다.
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
           left.lightmapIndex == right.lightmapIndex &&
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
                              left.lightmapIndex,
                              left.lightmapGeneration,
                              left.lightmapTexCoordPair,
                              left.sceneRow};
    const uint32 rightKey[] = {right.meshIndex,
                               right.meshGeneration,
                               right.cull,
                               right.materialIndex,
                               right.materialGeneration,
                               right.section,
                               right.passKey,
                               right.skinRow,
                               right.lightmapIndex,
                               right.lightmapGeneration,
                               right.lightmapTexCoordPair,
                               right.sceneRow};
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

    batch.receivesDecals = (passKey & BatchFlagNoDecals) == 0;
    batch.castContactShadow = (passKey & BatchFlagCastContactShadow) != 0;
    batch.alphaHoldout = (passKey & BatchFlagAlphaHoldout) != 0;
    batch.selfShadowOnly = (passKey & BatchFlagSelfShadowOnly) != 0;
}

// 인스턴스 플래그까지 본 컬 방향이다(53.3절). 뒷면을 그리는 인스턴스는 모든 pass에서, 양면으로
// 그림자를 드리우는 인스턴스는 그림자 pass에서만 컬하지 않는다.
graphics::CullMode DrawCullOf(uint32 instanceFlags, MeshPass pass,
                              graphics::CullMode cull) noexcept {
    const bool isShadow = pass == MeshPass::ShadowDepth || pass == MeshPass::ShadowMaterial;
    const uint32 bothSides =
        RenderInstanceDrawBackFaces | (isShadow ? uint32{RenderInstanceCastShadowTwoSided} : 0u);
    return (instanceFlags & bothSides) != 0 ? graphics::CullMode::None : cull;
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

} // namespace

bool IsInstanceMoving(const RenderScene& scene, uint32 row) noexcept {
    // 이번 프레임에 pose가 바뀐 skinned 행도 움직인다(38.5b절 RS12b). 입자는 늘 움직인다.
    if (scene.Kind(row) == RenderInstanceKind::Particles || scene.IsSkinMoving(row)) {
        return true;
    }

    const Mat4d& current = scene.LocalToWorld(row);
    const Mat4d& previous = scene.PreviousLocalToWorld(row);
    for (int index = 0; index < 16; ++index) {
        if (math::Abs(current.m[index] - previous.m[index]) > VelocityMoveTolerance) {
            return true;
        }
    }

    return false;
}

bool HasInstanceVelocity(const RenderScene& scene, uint32 row) noexcept {
    return scene.WorldOffsetWritesVelocity(row) || scene.HasPixelAnimation(row) ||
           IsInstanceMoving(scene, row);
}

Result<uint32> AppendTranslucentBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                        Span<const uint32> visibleRows, MeshPass pass,
                                        const Vec3d& cameraLocation, usize maxIndices,
                                        Allocator& scratch, Array<uint32>& indices,
                                        Array<InstanceBatch>& batches, Array<uint32>* candidates,
                                        uint32 hiddenFlags, ParticleDrawTable* particles,
                                        bool castersOnly,
                                        const TerrainBatchSource& terrain) noexcept {
    // 정렬 항목(우선순위 오름차순, 거리 내림차순)이다. 지형이면 row는 지형 행, item은 terrain.items
    // 번호다.
    struct TranslucentEntry {
        int32 priority = 0;
        double distance = 0.0;
        uint32 row = 0;
        uint32 gpuRow = 0;
        uint32 item = 0;
        bool terrain = false;
    };

    Array<TranslucentEntry> entries(scratch);
    const auto add = [&entries](const TranslucentEntry& entry) noexcept {
        return entries.TryPushBack(entry);
    };
    for (const uint32 row : visibleRows) {
        const uint32 gpuRow = gpuScene.GpuRowOf(row);
        if (gpuRow == NoGpuSceneRow || (scene.Flags(row) & hiddenFlags) != 0) {
            continue;
        }

        const Span<const DrawItemKey> items = scene.DrawItems(row);
        const bool particleRow = scene.Kind(row) == RenderInstanceKind::Particles;
        const Vec3d offset = scene.WorldBounds(row).origin - cameraLocation;
        const double distance =
            math::Sqrt(Dot(offset, offset)) + scene.TranslucencySortDistanceOffset(row);
        for (usize item = 0; item < items.Size(); ++item) {
            if (items[item].pass != pass ||
                (particleRow &&
                 (particles == nullptr ||
                  (castersOnly && !particles->Draws()[items[item].section].castShadow)))) {
                continue;
            }

            if (auto added = add(TranslucentEntry{scene.TranslucencySortPriority(row), distance,
                                                  row, gpuRow, static_cast<uint32>(item), false});
                !added) {
                return Result<uint32>::Failure(added.Error());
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
        if (auto added =
                add(TranslucentEntry{desc.translucencySortPriority, offset.Length(), row,
                                     terrain.table->GpuRow(row), static_cast<uint32>(item), true});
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

        return left.row != right.row ? left.row < right.row : left.item < right.item;
    });

    uint32 skipped = 0;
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
            if (batch.count != 0) {
                if (auto pushed = batches.TryPushBack(batch); !pushed) {
                    return Result<uint32>::Failure(pushed.Error());
                }
            }

            continue;
        }

        if (indices.Size() + 1 > maxIndices) {
            ++skipped;
            continue;
        }

        InstanceBatch batch;
        batch.pass = pass;
        batch.offset = static_cast<uint32>(indices.Size());
        batch.count = 1;
        if (entry.terrain) {
            const TerrainDrawItem& item = terrain.items[entry.item];
            batch.cull = item.cull;
            batch.material = item.material;
            batch.terrainRow = item.row;
            batch.terrainLod = item.lod;
            batch.terrainLodBlock = terrain.lodBlock;
            batch.terrainWireframe = item.wireframe;
            batch.cameraToBounds = terrain.table->Desc(item.row).bounds.origin - cameraLocation;
        } else {
            const DrawItemKey& key = scene.DrawItems(entry.row)[entry.item];
            batch.mesh = key.mesh;
            batch.cull = DrawCullOf(scene.Flags(entry.row), pass, key.cull);
            batch.material = key.material;
            batch.section = key.section;
            batch.cameraToBounds = scene.WorldBounds(entry.row).origin - cameraLocation;
            batch.skinRow =
                scene.Kind(entry.row) == RenderInstanceKind::SkinnedMesh ? entry.row : NoSkinRow;
            // 반투명 holdout(46.7절 HO4)은 인스턴스마다 묶음이라 플래그를 그대로 싣는다.
            batch.alphaHoldout = (scene.Flags(entry.row) & RenderInstanceAlphaHoldout) != 0;
        }

        if (auto pushed = batches.TryPushBack(batch); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        if (auto pushed = indices.TryPushBack(entry.gpuRow); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        if (candidates != nullptr) {
            if (auto pushed = candidates->TryPushBack(InstanceCandidateUnculledGroup); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }
    }

    return Result<uint32>::Success(skipped);
}

Result<uint32> AppendInstanceBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                     Span<const uint32> visibleRows, MeshPass pass,
                                     usize maxIndices, Allocator& scratch, Array<uint32>& indices,
                                     Array<InstanceBatch>& batches, bool movingOnly,
                                     Array<uint32>* candidates, uint32 candidateGroup,
                                     const InstanceScreenSizeLimit* sizeLimit, uint32 hiddenFlags,
                                     ParticleDrawTable* particles,
                                     uint32 skippedSectionStates) noexcept {
    Array<BatchEntry> entries(scratch);
    for (usize candidate = 0; candidate < visibleRows.Size(); ++candidate) {
        const uint32 row = visibleRows[candidate];
        const uint32 gpuRow = gpuScene.GpuRowOf(row);
        if (gpuRow == NoGpuSceneRow || (movingOnly && !HasInstanceVelocity(scene, row)) ||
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
        const Span<const DrawItemKey> items = scene.DrawItems(row);
        for (usize item = 0; item < items.Size(); ++item) {
            const DrawItemKey& key = items[item];
            if (key.pass != pass ||
                (skippedStates != 0 &&
                 (scene.SectionStates(row)[key.section].flags & skippedStates) != 0)) {
                continue;
            }

            // decal 수신은 base pass만 나눈다(스텐실 기준 값이 그리기마다 하나 — UE도 primitive마다
            // 스텐실 기준 값, BasePassRendering.cpp:1856–1888). flag는 묶을 때 읽는다(갱신에 draw
            // item을 다시 만들지 않는다).
            // contact shadow 시전(34.2절 RS10e1 — UE proxy CastShadow ∧ bCastContactShadow)도 base
            // pass만 나눈다(그리기마다 GBuffer per-object 값 하나). holdout(46.5절 HO2)은 base
            // pass·하늘(53.2절)과 물 pass(46.8절 HO5 — UE 물도 불투명 base pass다)만 나눈다(그리기
            // flag 하나).
            const uint32 instanceFlags = scene.Flags(row);
            uint32 passKey = 0;
            if (pass == MeshPass::BasePass) {
                const BasePassDrawState state = BasePassDrawStateOf(instanceFlags);
                passKey |= state.receivesDecals ? 0u : BatchFlagNoDecals;
                passKey |= state.castContactShadow ? BatchFlagCastContactShadow : 0u;
                // 자기 전용 그림자를 받는 표지(53.3절)도 그리기마다 하나다.
                passKey |= state.selfShadowOnly ? BatchFlagSelfShadowOnly : 0u;
            }

            const graphics::CullMode cull = DrawCullOf(instanceFlags, pass, key.cull);

            if (pass == MeshPass::BasePass || pass == MeshPass::Sky ||
                pass == MeshPass::SingleLayerWater) {
                passKey |=
                    (instanceFlags & RenderInstanceAlphaHoldout) != 0 ? BatchFlagAlphaHoldout : 0u;
            }

            // 스텐실 기준 값은 그리기마다, 쓰기 방식은 파이프라인마다 하나다(51.9.5절 PP6b).
            if (pass == MeshPass::CustomDepth) {
                const RenderCustomDepthDesc& customDepth = scene.CustomDepth(row);
                passKey = customDepth.stencilValue |
                          (static_cast<uint32>(customDepth.stencilMask) << BatchStencilMaskShift);
            }

            // 입자(53.13절)는 묶음마다 그리기 하나다. InstanceIndices에 항목을 두지 않는다.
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

                ApplyPassKey(pass, passKey, made.Value());
                if (made.Value().count != 0) {
                    if (auto pushed = batches.TryPushBack(made.Value()); !pushed) {
                        return Result<uint32>::Failure(pushed.Error());
                    }
                }

                continue;
            }

            const uint32 skinRow =
                scene.Kind(row) == RenderInstanceKind::SkinnedMesh ? row : NoSkinRow;
            if (auto pushed = entries.TryPushBack(BatchEntry{
                    key.mesh.slot.index, key.mesh.slot.generation, static_cast<uint32>(cull),
                    key.material.slot.index, key.material.slot.generation, key.section, passKey,
                    skinRow, key.lightmapAtlas.slot.index, key.lightmapAtlas.slot.generation,
                    key.lightmapTexCoordPair, row, gpuRow, static_cast<uint32>(item),
                    static_cast<uint32>(candidate)});
                !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }
    }

    entries.Sort([](const BatchEntry& left, const BatchEntry& right) noexcept {
        return Before(left, right);
    });

    uint32 skipped = 0;
    usize begin = 0;
    while (begin < entries.Size()) {
        usize end = begin + 1;
        while (end < entries.Size() && SameKey(entries[begin], entries[end])) {
            ++end;
        }

        const usize count = end - begin;
        if (indices.Size() + count > maxIndices) {
            ++skipped;
            begin = end;
            continue;
        }

        if (auto reserved = indices.TryEnsureCapacity(indices.Size() + count); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (candidates != nullptr) {
            if (auto reserved = candidates->TryEnsureCapacity(candidates->Size() + count);
                !reserved) {
                return Result<uint32>::Failure(reserved.Error());
            }
        }

        const DrawItemKey& key = scene.DrawItems(entries[begin].sceneRow)[entries[begin].item];
        InstanceBatch batch{pass,
                            key.mesh,
                            static_cast<graphics::CullMode>(entries[begin].cull),
                            key.material,
                            key.section,
                            static_cast<uint32>(indices.Size()),
                            static_cast<uint32>(count)};
        batch.skinRow = entries[begin].skinRow;
        batch.lightmapAtlas = key.lightmapAtlas;
        batch.lightmapTexCoordPair = key.lightmapTexCoordPair;
        ApplyPassKey(pass, entries[begin].passKey, batch);

        if (auto pushed = batches.TryPushBack(batch); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        for (usize index = begin; index < end; ++index) {
            (void)indices.TryPushBack(entries[index].gpuRow);
            if (candidates != nullptr) {
                (void)candidates->TryPushBack(
                    (entries[index].candidate & InstanceCandidateIndexMask) | candidateGroup);
            }
        }

        begin = end;
    }

    return Result<uint32>::Success(skipped);
}

} // namespace rocks::render
