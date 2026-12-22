#include <Core/Diagnostics/Log.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 장면 그림자 프레임이다(Docs/Design/Renderer 26.2–26.5절 RS3a): 그림자 광원 선택(directional 하나
// — priority → 휘도 → 행, local 상한 — 화면 반지름 큰 것부터), view별 CSM·공유 local 그림자 view,
// atlas 배치, 그림자 view마다 caster 판정과 묶음.
namespace rocks::render {

namespace {

// 선형 색의 휘도(Rec.709 계수 — 그림자 directional 고르기)다.
double Luminance(const Vec3d& color) noexcept {
    return color.x * 0.2126 + color.y * 0.7152 + color.z * 0.0722;
}

struct LocalCandidate {
    uint32 row = 0;
    double screenRadius = 0.0;
};

} // namespace

bool ShadowCasterOftenMoving(const RenderScene& scene, uint32 row) noexcept {
    return (scene.Flags(row) & RenderInstanceMovable) != 0 ||
           scene.Kind(row) == RenderInstanceKind::SkinnedMesh || scene.OcclusionExempt(row);
}

Result<void> Renderer::BuildShadows(const RenderScene& scene, const GpuScene& gpuScene) noexcept {
    shadows_.views.Clear();
    shadows_.batches.Clear();
    shadows_.ranges.Clear();
    shadows_.staticCasters.Clear();
    shadows_.terrainDraws.Clear();
    shadows_.atlas = ShadowAtlasStats{};
    shadows_.droppedDirectional = 0;
    shadows_.droppedLocal = 0;
    const RenderLightTable& lights = scene.Lights();
    const Span<const RenderViewResult> views = Views();

    // 그림자 directional(26.2절): view에 보이는 것 가운데 castShadows인 것 하나.
    Array<uint32> directional(*allocator_);
    Array<LocalCandidate> locals(*allocator_);
    for (const RenderViewResult& view : views) {
        // local은 view들 가운데 가장 큰 화면 반지름이다(UE ShadowSetup.cpp:4300–4344). view light
        // grid에 실린 local(localCount까지)만 후보다 — 잘린 광원은 그림자 데이터를 읽지
        // 않는다(26.7절).
        for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
            const uint32 row = view.lights.local[index];
            const RenderLightDesc& desc = lights.Desc(row);
            if (!desc.castShadows) {
                continue;
            }

            const double radius = LocalLightScreenRadius(view.view, desc);
            bool found = false;
            for (LocalCandidate& candidate : locals) {
                if (candidate.row == row) {
                    candidate.screenRadius = math::Max(candidate.screenRadius, radius);
                    found = true;
                }
            }

            if (!found) {
                if (auto pushed = locals.TryPushBack(LocalCandidate{row, radius}); !pushed) {
                    return pushed;
                }
            }
        }
    }

    // directional은 view 상한(4)과 무관하게 장면 테이블 전체에서 고른다(directional은 늘 보인다).
    if (!views.IsEmpty()) {
        for (uint32 row = 0; row < lights.RowCount(); ++row) {
            if (lights.IsRowAlive(row) && lights.Desc(row).kind == RenderLightKind::Directional &&
                lights.Desc(row).castShadows) {
                if (auto pushed = directional.TryPushBack(row); !pushed) {
                    return pushed;
                }
            }
        }
    }

    uint32 chosen = 0;
    bool hasDirectional = false;
    for (const uint32 row : directional) {
        const RenderLightDesc& desc = lights.Desc(row);
        if (!hasDirectional) {
            chosen = row;
            hasDirectional = true;
            continue;
        }

        const RenderLightDesc& best = lights.Desc(chosen);
        const bool better = desc.forwardShadingPriority != best.forwardShadingPriority
                                ? desc.forwardShadingPriority > best.forwardShadingPriority
                            : Luminance(desc.color) != Luminance(best.color)
                                ? Luminance(desc.color) > Luminance(best.color)
                                : row < chosen;
        if (better) {
            chosen = row;
        }
    }

    shadows_.droppedDirectional =
        directional.IsEmpty() ? 0u : static_cast<uint32>(directional.Size() - 1);

    // view별 CSM(26.3절 — view 순서, 가까운 단 먼저).
    if (hasDirectional) {
        const RenderLightDesc& sun = lights.Desc(chosen);
        for (usize viewIndex = 0; viewIndex < views.Size(); ++viewIndex) {
            CsmCascade cascades[MaxShadowCascades];
            const uint32 count =
                ComputeCsmCascades(views[viewIndex].view, sun, shadowSettings_, cascades);
            for (uint32 cascade = 0; cascade < count; ++cascade) {
                if (auto pushed = shadows_.views.TryPushBack(
                        MakeCascadeShadow(sun, chosen, static_cast<uint32>(viewIndex), cascade,
                                          cascades[cascade], shadowSettings_));
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    // local(26.2절 상한 — 화면 반지름 큰 것부터, 같으면 행).
    for (usize at = 1; at < locals.Size(); ++at) {
        for (usize scan = at; scan > 0; --scan) {
            const LocalCandidate& left = locals[scan - 1];
            const LocalCandidate& right = locals[scan];
            const bool swap = right.screenRadius > left.screenRadius ||
                              (right.screenRadius == left.screenRadius && right.row < left.row);
            if (!swap) {
                break;
            }

            const LocalCandidate held = locals[scan];
            locals[scan] = locals[scan - 1];
            locals[scan - 1] = held;
        }
    }

    for (usize index = 0; index < locals.Size(); ++index) {
        if (index >= shadowSettings_.maxLocalLights) {
            ++shadows_.droppedLocal;
            continue;
        }

        const RenderLightDesc& desc = lights.Desc(locals[index].row);
        const bool spot = desc.kind == RenderLightKind::Spot;
        const double texelsPerPixel =
            spot ? shadowSettings_.texelsPerPixelSpot : shadowSettings_.texelsPerPixelPoint;
        const LocalShadowResolution resolution =
            ComputeLocalShadowResolution(locals[index].screenRadius * texelsPerPixel,
                                         desc.shadowResolutionScale, shadowSettings_);
        if (resolution.innerResolution == 0) {
            continue;
        }

        if (spot) {
            if (auto pushed = shadows_.views.TryPushBack(
                    MakeSpotShadow(desc, locals[index].row, resolution.innerResolution,
                                   resolution.fadeAlpha, shadowSettings_));
                !pushed) {
                return pushed;
            }

            continue;
        }

        for (uint32 face = 0; face < ShadowPointFaceCount; ++face) {
            if (auto pushed = shadows_.views.TryPushBack(
                    MakePointFaceShadow(desc, locals[index].row, face, resolution.innerResolution,
                                        resolution.fadeAlpha, shadowSettings_));
                !pushed) {
                return pushed;
            }
        }
    }

    // voxel 전용 태양 그림자(36.6e절 BW5e): VoxelConeTracing view마다 clipmap 단계마다 VoxelSun
    // view 하나(목록 끝 — 강등·생략 우선순위가 가장 낮다). 광원은 CSM과 같은 그림자
    // directional이다.
    if (hasDirectional && voxelConeTracing_.sunShadowMap &&
        ValidateVoxelConeTracingSettings(voxelConeTracing_) == nullptr) {
        const RenderLightDesc& sun = lights.Desc(chosen);
        for (usize viewIndex = 0; viewIndex < views.Size(); ++viewIndex) {
            if (ResolveIndirectLightingMethods(views[viewIndex].view.post, indirectLightingCaps_)
                    .gi != DynamicGiMethod::VoxelConeTracing) {
                continue;
            }

            for (uint32 level = 0; level < voxelConeTracing_.levels; ++level) {
                if (auto pushed = shadows_.views.TryPushBack(MakeVoxelSunShadow(
                        sun, chosen, static_cast<uint32>(viewIndex), level, voxelConeTracing_,
                        views[viewIndex].view.cameraLocation));
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    auto packed = PackShadowAtlas(*allocator_, shadows_.views.View(), shadowSettings_.atlasMaxSize,
                                  shadowSettings_.minResolution);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    shadows_.atlas = packed.Value();
    // 강등한 그림자의 bias·snap을 새 해상도로 다시 계산한다(26.4절).
    for (ShadowViewSetup& setup : shadows_.views) {
        if (setup.placed) {
            ApplyShadowResolution(lights.Desc(setup.lightRow), shadowSettings_, setup);
        }
    }

    // caster 판정과 묶음(26.5절): 그림자를 드리우는 행만 한 번 모으고(숨은 caster도 — Visible은
    // 보지 않는다, 26.7절), point 광원은 반경 구로 한 번 거른 집합을 면 여섯이 같이 쓴다. 공간
    // 색인을 쓰는 판정은 RS-T8이다.
    Array<uint32> candidates(*allocator_);
    Array<uint32> pointCandidates(*allocator_);
    Array<uint32> casters(*allocator_);
    Array<uint32> movingCasters(*allocator_);
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        const uint32 flags = scene.Flags(row);
        if (scene.IsRowAlive(row) && (flags & RenderInstanceCastShadow) != 0) {
            if (auto pushed = candidates.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    uint32 pointRow = 0;
    bool pointReady = false;
    uint32 skipped = 0;
    if (auto reserved = shadows_.ranges.TryResize(shadows_.views.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < shadows_.views.Size(); ++index) {
        const ShadowViewSetup& setup = shadows_.views[index];
        ShadowViewBatches& range = shadows_.ranges[index];
        range = ShadowViewBatches{};
        if (!setup.placed) {
            continue;
        }

        const Array<uint32>* source = &candidates;
        if (setup.kind == ShadowViewKind::PointFace) {
            if (!pointReady || pointRow != setup.lightRow) {
                pointCandidates.Clear();
                const RenderLightDesc& light = lights.Desc(setup.lightRow);
                for (const uint32 row : candidates) {
                    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
                    const double reach = light.attenuationRadius + bounds.sphereRadius;
                    const Vec3d offset = bounds.origin - light.position;
                    if (Dot(offset, offset) <= reach * reach) {
                        if (auto pushed = pointCandidates.TryPushBack(row); !pushed) {
                            return pushed;
                        }
                    }
                }

                pointRow = setup.lightRow;
                pointReady = true;
            }

            source = &pointCandidates;
        }

        // local view(와 CSM 캐시를 켠 CSM 단)는 정적 시전 물체를 앞에, 자주 움직이는 물체를 뒤에
        // 둔다(43.5c절 BW3a·43.5d절 BW3b — 그림자 캐시가 앞 몫만 캐시한다).
        // VoxelSun은 캐시하지 않아 나누지 않는다(36.6e절 BW5e).
        const bool split = setup.kind == ShadowViewKind::Cascade
                               ? shadowSettings_.cache.csmCaching
                               : setup.kind != ShadowViewKind::VoxelSun;
        casters.Clear();
        movingCasters.Clear();
        range.staticCasterOffset = static_cast<uint32>(shadows_.staticCasters.Size());
        for (const uint32 row : *source) {
            const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
            if (!ShadowCasterOverlaps(setup, bounds.origin, bounds.sphereRadius)) {
                continue;
            }

            if (split && ShadowCasterOftenMoving(scene, row)) {
                if (auto pushed = movingCasters.TryPushBack(row); !pushed) {
                    return pushed;
                }

                continue;
            }

            if (auto pushed = casters.TryPushBack(row); !pushed) {
                return pushed;
            }

            if (split) {
                if (auto pushed = shadows_.staticCasters.TryPushBack(ShadowStaticCaster{
                        row, scene.ShapeFrame(row), scene.MaterialRevision(row)});
                    !pushed) {
                    return pushed;
                }
            }
        }

        // 지형 caster(45.2.9절 TNR1b3 — 정적 caster, 서명은 메시 뒤)다.
        if (auto terrain = AddShadowTerrain(scene, setup, split, range); !terrain) {
            return terrain;
        }

        range.staticCasterCount =
            static_cast<uint32>(shadows_.staticCasters.Size()) - range.staticCasterOffset;
        // 정적 몫 → 움직임 몫 순으로 pass마다 묶음을 붙인다.
        const auto append = [&](MeshPass pass, uint32& offset, uint32& count,
                                uint32& staticCount) noexcept -> Result<void> {
            offset = static_cast<uint32>(shadows_.batches.Size());
            const Span<const uint32> parts[] = {casters.View(), movingCasters.View()};
            for (usize part = 0; part < 2; ++part) {
                auto appended = AppendInstanceBatches(
                    scene, gpuScene, parts[part], pass, maxInstanceIndices_, *allocator_,
                    instanceIndices_, shadows_.batches, false, &instanceCandidates_);
                if (!appended) {
                    return Result<void>::Failure(appended.Error());
                }

                skipped += appended.Value();
                if (part == 0) {
                    staticCount = static_cast<uint32>(shadows_.batches.Size()) - offset;
                }
            }

            count = static_cast<uint32>(shadows_.batches.Size()) - offset;
            return Result<void>::Success();
        };
        if (auto appended = append(MeshPass::ShadowDepth, range.depthOffset, range.depthCount,
                                   range.depthStaticCount);
            !appended) {
            return appended;
        }

        if (auto appended = append(MeshPass::ShadowMaterial, range.materialOffset,
                                   range.materialCount, range.materialStaticCount);
            !appended) {
            return appended;
        }

        // 나누지 않은 CSM 단은 정적 몫이 없다.
        if (!split) {
            range.depthStaticCount = 0;
            range.materialStaticCount = 0;
        }
    }

    // view별 광원 데이터의 그림자 칸(26.7절 — 광원 순서는 directional 다음 local, LightGrid.cpp):
    // 그 광원의 그림자 view 데이터(view 카메라 기준, ShadowViewFloat4Count씩)를 광원 데이터 뒤에
    // 붙이고 (첫 데이터의 float4 위치, 수, fade alpha, sharpen 배율 = UE ShadowSharpen·7 + 1)을
    // 적는다. 광원 데이터가 장치 typed buffer 상한을 넘으면 그 광원은 그림자 없이 그린다(값이 바뀔
    // 때 Warning).
    uint32 overLimit = 0;
    // 구름 불투명 그림자(44.5d절 VC4b2 — UE GetFirstWholeSceneShadowMap, CSM은 먼 단부터 정렬):
    // 대기 광원 0이 그림자 directional이고 castShadowsOnClouds면 view마다 그 광원의 배치된 가장 먼
    // cascade 데이터 위치를 구름 상수에 넣는다.
    const RenderLightDesc* cloudLight = lights.AtmosphereLight(0);
    const bool cloudOpaqueShadow = hasDirectional &&
                                   volumetricCloud_.sampleAtmosphericLightShadowmap &&
                                   cloudLight != nullptr && cloudLight == &lights.Desc(chosen) &&
                                   cloudLight->castShadowsOnClouds;
    // 실시간 sky light capture 구름의 불투명 그림자(44.5f절 VC6d3 — UE :494–545): CVar를 켜면
    // 주 view(capture가 아닌 첫 view)의 대기 광원 0 whole-scene 그림자(위 구름 불투명 그림자와 같은
    // 단)를 읽는다. UE는 이때 광원의 castShadowsOnClouds·sample_atmospheric_light_shadowmap을 보지
    // 않는다(CloudRC.bSkipAtmosphericLightShadowmap = !ShadowFromOpaque).
    const bool captureOpaqueShadow = hasDirectional && skyLight_.cloud &&
                                     volumetricCloud_.skyCaptureShadowFromOpaque &&
                                     cloudLight != nullptr && cloudLight == &lights.Desc(chosen);
    const ShadowViewSetup* captureShadowSetup = nullptr;
    for (usize viewIndex = 0; viewIndex < viewCount_; ++viewIndex) {
        RenderViewResult& result = views_[viewIndex];
        ViewLightGrid& grid = result.lightGrid;
        bool cloudShadowFound = false;
        usize cloudShadowAt = 0;
        const ShadowViewSetup* captureFound = nullptr;
        const auto fill = [&](usize slot, uint32 row) noexcept -> Result<void> {
            const RenderLightDesc& desc = lights.Desc(row);
            const usize base = grid.forwardLightData.Size();
            uint32 count = 0;
            float fade = 1.0f;
            for (const ShadowViewSetup& setup : shadows_.views) {
                // VoxelSun은 voxel 주입만 읽는다(36.6e절 BW5e — 화면 조명 칸에 넣지 않는다).
                const bool mine =
                    setup.lightRow == row && setup.kind != ShadowViewKind::VoxelSun &&
                    (setup.kind != ShadowViewKind::Cascade || setup.viewIndex == viewIndex);
                if (!mine) {
                    continue;
                }

                if (grid.forwardLightData.Size() + ShadowViewFloat4Count > maxLightGridEntries_) {
                    // 넘치면 이 광원의 그림자를 모두 뺀다.
                    if (auto resized = grid.forwardLightData.TryResize(base); !resized) {
                        return resized;
                    }

                    count = 0;
                    ++overLimit;
                    cloudShadowFound = cloudShadowFound && row != chosen;
                    captureFound = row == chosen ? nullptr : captureFound;
                    break;
                }

                if (count == 0) {
                    fade = setup.fadeAlpha;
                }

                const usize at = grid.forwardLightData.Size();
                if (auto resized = grid.forwardLightData.TryResize(at + ShadowViewFloat4Count);
                    !resized) {
                    return resized;
                }

                PackShadowViewData(setup, desc, shadowSettings_, result.view.cameraLocation,
                                   shadows_.atlas.size, &grid.forwardLightData[at]);
                if (cloudOpaqueShadow && row == chosen && setup.kind == ShadowViewKind::Cascade &&
                    setup.placed) {
                    cloudShadowFound = true;
                    cloudShadowAt = at;
                }

                if (captureOpaqueShadow && row == chosen && setup.kind == ShadowViewKind::Cascade &&
                    setup.placed) {
                    captureFound = &setup;
                }

                ++count;
            }

            grid.forwardLightData[slot * ForwardLightFloat4Count + 6] =
                shader::ShaderFloat4{static_cast<float>(base), static_cast<float>(count), fade,
                                     desc.shadowSharpen * 7.0f + 1.0f};
            return Result<void>::Success();
        };

        usize slot = 0;
        for (const uint32 row : result.lights.directional) {
            if (auto filled = fill(slot++, row); !filled) {
                return filled;
            }
        }

        for (uint32 index = 0; index < grid.localCount; ++index) {
            if (auto filled = fill(slot++, result.lights.local[index]); !filled) {
                return filled;
            }
        }

        if (captureShadowSetup == nullptr && captureFound != nullptr && !result.skyLightCapture &&
            !result.reflectionCapture) {
            captureShadowSetup = captureFound;
        }

        result.volumetricCloudConstants.cloudOpaqueShadow =
            shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
        if (result.volumetricCloud && cloudShadowFound) {
            const ShadowDistanceFade fade = ComputeShadowDistanceFade(*cloudLight, shadowSettings_);
            result.volumetricCloudConstants.cloudOpaqueShadow = shader::ShaderFloat4{
                static_cast<float>(cloudShadowAt), static_cast<float>(fade.scale),
                static_cast<float>(fade.offset), 1.0f};
        }
    }

    // capture 구름 불투명 그림자 데이터(44.5f절 VC6d3): 고른 cascade를 capture 위치 기준으로 다시
    // 묶어(face view의 translated world가 capture 위치다) face 구름 상수가 그 첫 칸을 가리킨다.
    skyLight_.cloudOpaqueShadow = false;
    if (captureShadowSetup != nullptr) {
        PackShadowViewData(*captureShadowSetup, *cloudLight, shadowSettings_,
                           skyLight_.desc.capturePosition, shadows_.atlas.size,
                           skyLight_.cloudOpaqueShadowData);
        const ShadowDistanceFade fade = ComputeShadowDistanceFade(*cloudLight, shadowSettings_);
        for (SkyCloudCaptureFace& face : skyLight_.cloudFaces) {
            face.cloudConstants.cloudOpaqueShadow = shader::ShaderFloat4{
                0.0f, static_cast<float>(fade.scale), static_cast<float>(fade.offset), 1.0f};
        }

        skyLight_.cloudOpaqueShadow = true;
    }

    if (overLimit != lastShadowOverLimit_ && overLimit > 0) {
        Log::Warning(
            LogRenderer,
            "{Count} light shadows do not fit the light data buffer (device typed buffer of "
            "{Limit} elements) and are drawn without shadows",
            overLimit, maxLightGridEntries_);
    }

    lastShadowOverLimit_ = overLimit;
    skippedBatches_ += skipped;
    // 그림자 묶음 생략은 수가 바뀔 때 한 번 알린다(view 묶음을 먼저 만들어 view 그리기는 밀리지
    // 않는다).
    if (skipped != lastShadowSkipped_ && skipped > 0) {
        Log::Error(LogRenderer,
                   "InstanceIndices exceed {Limit} entries: {Skipped} shadow draw batches were not "
                   "drawn this frame",
                   maxInstanceIndices_, skipped);
    }

    lastShadowSkipped_ = skipped;
    // 생략·강등은 수가 바뀔 때 Warning 한 번이다(26.4절 — 조용히 빠뜨리지 않는다).
    if (shadows_.atlas.demoted != lastShadowDemoted_ ||
        shadows_.atlas.dropped != lastShadowDropped_) {
        if (shadows_.atlas.demoted > 0 || shadows_.atlas.dropped > 0) {
            Log::Warning(LogRenderer,
                         "Shadow atlas ({Size} texels) is full: {Demoted} shadows were drawn at a "
                         "lower resolution and {Dropped} lights are drawn without shadows",
                         shadows_.atlas.size, shadows_.atlas.demoted, shadows_.atlas.dropped);
        }

        lastShadowDemoted_ = shadows_.atlas.demoted;
        lastShadowDropped_ = shadows_.atlas.dropped;
    }

    if (shadows_.droppedDirectional != lastShadowDroppedDirectional_ ||
        shadows_.droppedLocal != lastShadowDroppedLocal_) {
        if (shadows_.droppedDirectional > 0 || shadows_.droppedLocal > 0) {
            Log::Warning(LogRenderer,
                         "{Directional} shadow casting directional lights beyond the first and "
                         "{Local} local lights over the limit of {Limit} are drawn without shadows",
                         shadows_.droppedDirectional, shadows_.droppedLocal,
                         shadowSettings_.maxLocalLights);
        }

        lastShadowDroppedDirectional_ = shadows_.droppedDirectional;
        lastShadowDroppedLocal_ = shadows_.droppedLocal;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
