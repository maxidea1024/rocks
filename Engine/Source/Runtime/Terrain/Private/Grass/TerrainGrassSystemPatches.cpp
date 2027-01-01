// 지형 grass의 배치(Docs/Design/Terrain 6.8.4절 — UE ALandscapeProxy::UpdateGrass,
// LandscapeGrass.cpp:2850–3270): patch와 구역의 판, 배치 작업, 인스턴스 컴포넌트.
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.generated.h>
#include <Terrain/Grass/TerrainGrassActor.generated.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>

#include "../TerrainLog.h"
#include "../World/TerrainObjectGone.h"
#include "TerrainGrassGeometry.h"
#include "TerrainGrassSystemState.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 서두르는 동안(SetPrioritized) 한 번에 하는 일의 배율이다(UE PrioritizedMultiplier).
constexpr int32 PrioritizedGrassFactor = 4;

bool GrassCandidateBefore(const TerrainGrassCandidate& left,
                          const TerrainGrassCandidate& right) noexcept {
    if (left.hasGrass != right.hasGrass) {
        return !left.hasGrass;
    }

    if (left.distance != right.distance) {
        return left.distance < right.distance;
    }

    if (left.entry != right.entry) {
        return left.entry < right.entry;
    }

    return left.patch != right.patch ? left.patch < right.patch : left.section < right.section;
}

bool GrassBoxesTouch(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min.x <= right.max.x && right.min.x <= left.max.x && left.min.y <= right.max.y &&
           right.min.y <= left.max.y && left.min.z <= right.max.z && right.min.z <= left.max.z;
}

uint64 HashGrassPoint(uint64 seed, const Vec3d& point) noexcept {
    uint64 hash = HashCombine(seed, platform::BitCast<uint64>(point.x));
    hash = HashCombine(hash, platform::BitCast<uint64>(point.y));
    return HashCombine(hash, platform::BitCast<uint64>(point.z));
}

// 제외 상자는 world에 있으므로 같은 상자라도 지형이 움직이면 덮는 자리가 다르다.
uint64 HashGrassFrame(const Transform& toWorld) noexcept {
    const Quatd& rotation = toWorld.rotation;
    const uint64 hash = HashGrassPoint(HashGrassPoint(1, toWorld.translation),
                                       Vec3d(rotation.x, rotation.y, rotation.z));
    return HashCombine(hash, platform::BitCast<uint64>(rotation.w));
}

int32 ToGrassCullDistance(float distance) noexcept {
    constexpr float Limit = 1.0e9f;
    return static_cast<int32>(math::Clamp(distance, 0.0f, Limit));
}

// 새 컴포넌트의 값이다(UE FGrassBuilderBase 뒤의 컴포넌트 설정 — LandscapeGrass.cpp:3010–3110).
Result<void> SetUpGrassComponent(GrassInstancedStaticMeshComponent& component,
                                 const TerrainGrassPatch& patch, int32 seed, bool movable,
                                 bool holdout, bool rayTracing) noexcept {
    const TerrainGrassVarietyValues& values = patch.Values();
    component.SetMobility(movable ? ComponentMobility::Movable : ComponentMobility::Static);
    if (auto set = component.SetCollisionEnabled(CollisionEnabled::NoCollision); !set) {
        return set;
    }

    if (auto set = component.SetDisableCollision(true); !set) {
        return set;
    }

    if (auto set = component.SetStaticMesh(values.mesh); !set) {
        return set;
    }

    if (values.minLod >= 0) {
        if (auto set = component.SetMinLod(values.minLod); !set) {
            return set;
        }

        component.SetOverrideMinLod(true);
    }

    if (auto set = component.SetWorldPositionOffsetDisableDistance(
            values.worldPositionOffsetDisableDistance);
        !set) {
        return set;
    }

    for (usize slot = 0; slot < values.overrideMaterials.Size(); ++slot) {
        if (auto set =
                component.SetMaterial(static_cast<int32>(slot), values.overrideMaterials[slot]);
            !set) {
            return set;
        }
    }

    const bool castShadow = values.castDynamicShadow || values.castContactShadow;
    component.SetCastShadow(castShadow);
    component.SetCastDynamicShadow(values.castDynamicShadow);
    component.SetCastContactShadow(values.castContactShadow);
    component.SetCastStaticShadow(false);
    component.SetAffectDistanceFieldLighting(values.affectDistanceFieldLighting);
    component.SetReceivesDecals(values.receivesDecals);
    component.SetVisibleInRayTracing(rayTracing);
    component.SetLightingChannels(values.lightingChannels);
    component.SetHoldout(holdout);
    component.SetSelectable(false);
    component.SetCanEverAffectNavigation(false);
    component.SetGenerateOverlapEvents(false);
    component.SetInstancingRandomSeed(seed);
    component.SetCullDistances(ToGrassCullDistance(patch.startCullDistance),
                               ToGrassCullDistance(patch.endCullDistance));
    component.SetVisibility(!patch.IsHidden());
    return Result<void>::Success();
}

void DestroyGrassComponent(World& world, ObjectHandle component) noexcept {
    // 이미 사라졌으면(지형 Actor의 Level이 내려감) 할 일이 없다.
    if (!component.IsNull()) {
        (void)world.DestroyComponent(component);
    }
}

} // namespace

void TerrainGrassJob::Run() noexcept {
    auto placed = placement.Place();
    if (!placed) {
        error = placed.Error();
        return;
    }

    instances = Move(placed.Value());
    if (auto prepared =
            instances.Prepare(placement.seed, meshBounds.HasValue() ? &*meshBounds : nullptr);
        !prepared) {
        error = prepared.Error();
    }
}

Result<void> TerrainGrassSystem::State::RefreshPatches(World& world, TerrainGrassEntry& entry,
                                                       const TerrainGrassProxy& proxy,
                                                       const TerrainGrassFrame& frame) noexcept {
    if (entry.patchSource == entry.source && entry.patchSettings == settingsSerial &&
        entry.patchOverrides == proxy.overridesSerial && entry.patchScale == frame.scale) {
        return Result<void>::Success();
    }

    entry.hasLoadingType = false;
    entry.hasFailedType = false;
    for (TerrainGrassPatch& patch : entry.patches) {
        patch.kept = false;
    }

    for (const TerrainGrassTypeBinding& binding : entry.types->Bindings()) {
        if (auto refreshed = RefreshGrass(world, entry, proxy, frame, binding); !refreshed) {
            // 번호를 적지 않았으므로 다음 Tick에 다시 한다.
            return refreshed;
        }
    }

    for (usize index = entry.patches.Size(); index > 0; --index) {
        if (!entry.patches[index - 1].kept) {
            ClearPatch(world, entry.patches[index - 1]);
            (void)entry.patches.TryRemoveAt(index - 1);
        }
    }

    entry.farthestCull = 0.0f;
    for (const TerrainGrassPatch& patch : entry.patches) {
        entry.farthestCull = math::Max(entry.farthestCull, patch.endCullDistance);
    }

    entry.patchSource = entry.source;
    entry.patchSettings = settingsSerial;
    entry.patchOverrides = proxy.overridesSerial;
    entry.patchScale = frame.scale;
    return Result<void>::Success();
}

Result<void> TerrainGrassSystem::State::RefreshGrass(
    World& world, TerrainGrassEntry& entry, const TerrainGrassProxy& proxy,
    const TerrainGrassFrame& frame, const TerrainGrassTypeBinding& binding) noexcept {
    if (entry.map->FindPlane(binding.grass) == nullptr) {
        return Result<void>::Success();
    }

    AssetId id = binding.type;
    for (const TerrainGrassTypeBinding& item : proxy.overrides) {
        if (item.grass == binding.grass) {
            id = item.type;
            break;
        }
    }

    if (id.IsNull()) {
        return Result<void>::Success();
    }

    TerrainGrassTypeRecord* record = types.Acquire(world, id, &TerrainGrassSystem::OnTypeReady);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (record->state == TerrainGrassTypeState::Loading) {
        entry.hasLoadingType = true;
        // 새 종류를 읽는 동안 앞의 grass를 그대로 둔다.
        for (TerrainGrassPatch& patch : entry.patches) {
            patch.kept = patch.kept || patch.grass == binding.grass;
        }

        return Result<void>::Success();
    }

    if (record->state != TerrainGrassTypeState::Ready) {
        entry.hasFailedType = true;
        return Result<void>::Success();
    }

    const TerrainGrassTypeValues& values = *record->values;
    const Vec2d size(frame.scale.x * entry.sizeQuads, frame.scale.y * entry.sizeQuads);
    uint32 haltonStart = 1;
    for (usize index = 0; index < values.varieties.Size(); ++index) {
        const TerrainGrassVarietyValues& variety = values.varieties[index];
        const float density = variety.density.ValueFor(console.quality) *
                              (values.enableDensityScaling ? console.densityScale : 1.0f);
        TerrainGrassPatch next;
        next.endCullDistance =
            variety.endCullDistance.ValueFor(console.quality) * console.cullDistanceScale;
        if (variety.mesh.IsNull() || !(density > 0.0f) || !(next.endCullDistance > 0.0f)) {
            continue;
        }

        next.layout = TerrainGrassLayout::Make(size, density, console.maxInstancesPerComponent);
        if (next.layout.IsEmpty()) {
            continue;
        }

        if (next.layout.densityReduced && !record->varieties[index].densityWarned) {
            record->varieties[index].densityWarned = true;
            Log::Warning(terrain::LogTerrain,
                         "Variety {Variety} of terrain grass type {Asset} is too dense for "
                         "terrain.grass.max_instances_per_component ({Limit}), so fewer instances "
                         "are placed",
                         index, id, console.maxInstancesPerComponent);
        }

        next.grass = binding.grass;
        next.variety = static_cast<int32>(index);
        next.type = id;
        next.values = record->values;
        next.map = entry.map;
        next.scale = frame.scale;
        next.startCullDistance =
            variety.startCullDistance.ValueFor(console.quality) * console.cullDistanceScale;
        if (!variety.rules.useGrid) {
            next.haltonStart = haltonStart;
            haltonStart +=
                next.layout.SectionCandidates() * static_cast<uint32>(next.layout.SectionCount());
        }

        if (auto refreshed = RefreshVariety(world, entry, Move(next)); !refreshed) {
            return refreshed;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainGrassSystem::State::RefreshVariety(World& world, TerrainGrassEntry& entry,
                                                       TerrainGrassPatch&& next) noexcept {
    TerrainGrassPatch* found = nullptr;
    for (TerrainGrassPatch& patch : entry.patches) {
        if (patch.grass == next.grass && patch.variety == next.variety) {
            found = &patch;
            break;
        }
    }

    const usize sectionCount = static_cast<usize>(next.layout.SectionCount());
    if (found == nullptr) {
        if (auto sized = next.sections.TryResize(sectionCount); !sized) {
            return sized;
        }

        next.revision = NextSerial();
        next.kept = true;
        return entry.patches.TryPushBack(Move(next));
    }

    TerrainGrassPatch& patch = *found;
    const bool isResplit =
        patch.type != next.type || !(patch.values->state == next.values->state) ||
        patch.layout.sectionsPerSide != next.layout.sectionsPerSide || patch.scale != next.scale;
    if (isResplit) {
        Array<TerrainGrassSection> sections(TerrainAllocator());
        if (auto sized = sections.TryResize(sectionCount); !sized) {
            return sized;
        }

        RetireSections(world, patch);
        patch.sections = Move(sections);
    }

    const bool isMoved = isResplit || !(patch.map == next.map) ||
                         patch.layout.candidatesPerSide != next.layout.candidatesPerSide ||
                         patch.haltonStart != next.haltonStart;
    const bool isCullChanged = !isResplit && (patch.startCullDistance != next.startCullDistance ||
                                              patch.endCullDistance != next.endCullDistance);
    patch.type = next.type;
    patch.values = Move(next.values);
    patch.map = Move(next.map);
    patch.scale = next.scale;
    patch.layout = next.layout;
    patch.haltonStart = next.haltonStart;
    patch.startCullDistance = next.startCullDistance;
    patch.endCullDistance = next.endCullDistance;
    patch.kept = true;
    if (isMoved) {
        patch.revision = NextSerial();
    }

    if (isCullChanged) {
        for (const TerrainGrassSection& section : patch.sections) {
            if (!section.component.IsNull()) {
                (void)world.With<GrassInstancedStaticMeshComponent>(
                    section.component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
                        value.SetCullDistances(ToGrassCullDistance(patch.startCullDistance),
                                               ToGrassCullDistance(patch.endCullDistance));
                    });
            }
        }
    }

    return Result<void>::Success();
}

void TerrainGrassSystem::State::ApplyRayTracing(World& world) noexcept {
    const auto apply = [&](ObjectHandle component) noexcept {
        if (!component.IsNull()) {
            (void)world.With<GrassInstancedStaticMeshComponent>(
                component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
                    value.SetVisibleInRayTracing(console.rayTracing);
                });
        }
    };
    for (const UniquePtr<TerrainGrassEntry>& entry : entries) {
        for (const TerrainGrassPatch& patch : entry->patches) {
            for (const TerrainGrassSection& section : patch.sections) {
                apply(section.component);
            }

            // 새것이 다 놓일 때까지 보이는 옛 컴포넌트다.
            for (const ObjectHandle component : patch.retired) {
                apply(component);
            }
        }
    }
}

void TerrainGrassSystem::State::VisitSections(World& world) noexcept {
    candidates.Clear();
    heldCandidates.Clear();
    hasExpired = false;
    const double guardBand = math::Max(console.guardBand, console.guardBandDiscard);
    for (usize index = 0; index < entries.Size(); ++index) {
        TerrainGrassEntry& entry = *entries[index];
        const TerrainGrassFrame* frame = FindFrame(entry.terrain);
        if (frame == nullptr || (frame->views.IsEmpty() && frame->holdViews.IsEmpty())) {
            continue;
        }

        // 큰 지형은 대부분이 멀다. 놓은 것이 없는 먼 component는 상자 하나로 거른다.
        const Box<double> box = GrassBox(entry, entry.patchScale, 1, IntVec2{});
        const double nearest = math::Min(GrassDistance(box, frame->views.View()),
                                         GrassDistance(box, frame->holdViews.View()));
        if (!entry.active && nearest > entry.farthestCull * guardBand) {
            continue;
        }

        entry.active = false;
        for (usize patch = 0; patch < entry.patches.Size(); ++patch) {
            entry.active = VisitPatch(world, index, patch, *frame) || entry.active;
        }
    }

    algo::Sort(candidates.View(), GrassCandidateBefore);
    algo::Sort(heldCandidates.View(), GrassCandidateBefore);
}

bool TerrainGrassSystem::State::VisitPatch(World& world, usize entryIndex, usize patchIndex,
                                           const TerrainGrassFrame& frame) noexcept {
    const TerrainGrassEntry& entry = *entries[entryIndex];
    TerrainGrassPatch& patch = entries[entryIndex]->patches[patchIndex];
    const double createDistance = static_cast<double>(patch.endCullDistance) * console.guardBand;
    const double keepDistance = math::Max(
        createDistance, static_cast<double>(patch.endCullDistance) * console.guardBandDiscard);
    const bool hasViews = !frame.views.IsEmpty();
    bool isComplete = true;
    // 기다리는 구역이 모두 실패했으면 첫 까닭이다.
    bool isStuck = true;
    ErrorCode stuckError = ErrorCode::None;
    bool isActive = patch.IsHidden();
    for (usize index = 0; index < patch.sections.Size(); ++index) {
        TerrainGrassSection& section = patch.sections[index];
        isActive = isActive || section.WasPlaced() || section.job != 0;
        const Box<double> box = GrassSectionBox(entry, patch, index);
        const double distance = GrassDistance(box, frame.views.View());
        const double holdDistance = GrassDistance(box, frame.holdViews.View());
        const bool isKept = math::Min(distance, holdDistance) <= keepDistance;
        if (isKept) {
            if (!section.WasPlaced() && section.lastNearFrame + 1 < this->frame) {
                // 떠났다가 다시 온 구역이다. 옛 실패로 판정하지 않는다.
                section.error = ErrorCode::None;
            }

            section.lastNearTime = time;
            section.lastNearFrame = this->frame;
        }

        // 만드는 거리 밖이라도 아직 보일 수 있는 컴포넌트는 새 입력을 따른다.
        const double wantedDistance = section.component.IsNull() ? createDistance : keepDistance;
        const bool isViewed = distance <= wantedDistance;
        const bool isHeld = holdDistance <= wantedDistance;
        if (isViewed || isHeld) {
            if (section.boxesSerial != exclusionsSerial) {
                (void)GatherBoxes(entry, patch, index, frame, section.boxes, nullptr);
                section.boxesSerial = exclusionsSerial;
            }

            // 제외 상자가 매 프레임 움직이면 최신인 때가 없다. 한 번 놓은 구역은 바꿔 보일 수 있다.
            // 쥔 자리의 구역은 지금 화면의 교체를 늦추지 않는다.
            if (!section.WasPlaced() && (isViewed || !hasViews)) {
                isComplete = false;
                const ErrorCode error =
                    section.error != ErrorCode::None ? section.error : section.startError;
                isStuck = isStuck && error != ErrorCode::None;
                stuckError = stuckError == ErrorCode::None ? error : stuckError;
            }

            section.startError = ErrorCode::None;
            if (section.IsPlaced(patch.revision) || section.job != 0) {
                continue;
            }

            TerrainGrassCandidate candidate{
                distance, entryIndex,          patchIndex,
                index,    section.WasPlaced(), section.placedRevision == patch.revision};
            Result<void> added =
                isViewed ? candidates.TryPushBack(candidate) : Result<void>::Success();
            if (added && isHeld) {
                candidate.distance = holdDistance;
                added = heldCandidates.TryPushBack(candidate);
            }

            if (!added) {
                section.startError = added.Error();
                ReportFailure(added.Error());
            }

            continue;
        }

        // 그린 카메라가 없으면 지우지 않는다.
        if (!hasViews) {
            continue;
        }

        const uint64 framesAway = this->frame - section.lastNearFrame;
        if (!section.WasPlaced() || isKept || time - section.lastNearTime < console.minTimeToKeep ||
            framesAway < static_cast<uint64>(console.minFramesToKeep)) {
            continue;
        }

        if (section.component.IsNull()) {
            section.placedRevision = 0;
            section.error = ErrorCode::None;
        } else if (!hasExpired || section.lastNearFrame < expiredFrame) {
            hasExpired = true;
            expiredFrame = section.lastNearFrame;
            expired = TerrainGrassCandidate{distance, entryIndex, patchIndex, index, true, false};
        }
    }

    patch.swapError = !isComplete && isStuck ? stuckError : ErrorCode::None;
    if (isComplete && patch.IsHidden()) {
        RevealSections(world, patch);
    }

    return isActive;
}

bool TerrainGrassSystem::State::GatherBoxes(const TerrainGrassEntry& entry,
                                            const TerrainGrassPatch& patch, usize section,
                                            const TerrainGrassFrame& frame, uint64& hash,
                                            Array<Box<double>>* out) const noexcept {
    hash = 0;
    if (exclusions.IsEmpty() || console.ignoreExcludeBoxes) {
        return true;
    }

    // jitter가 구역 밖으로 옮긴 인스턴스도 들도록 자리 하나만큼 넓힌다.
    const Box<double> local = GrassSectionBox(entry, patch, section);
    const double margin = math::Max(local.max.x - local.min.x, local.max.y - local.min.y) /
                          patch.layout.candidatesPerSide;
    ComponentBounds bounds;
    bounds.origin = (local.min + local.max) * 0.5;
    bounds.boxExtent = (local.max - local.min) * 0.5 + Vec3d(margin, margin, 0.0);
    bounds.sphereRadius = bounds.boxExtent.Length();
    const ComponentBounds placed =
        TransformComponentBounds(bounds, frame.toWorld.ToMatrix(), BoundsSphereRule::BoxExtent);
    Box<double> world;
    world.min = placed.origin - placed.boxExtent;
    world.max = placed.origin + placed.boxExtent;
    for (const TerrainGrassExclusion& exclusion : exclusions) {
        if (!GrassBoxesTouch(exclusion.box, world)) {
            continue;
        }

        if (hash == 0) {
            hash = HashGrassFrame(frame.toWorld);
        }

        hash = HashGrassPoint(HashGrassPoint(hash, exclusion.box.min), exclusion.box.max);
        if (out != nullptr && !out->TryPushBack(exclusion.box)) {
            return false;
        }
    }

    return true;
}

void TerrainGrassSystem::State::StartJobs(World& world) noexcept {
    // 한 줄에 세우면 쥔 자리의 가까운 구역이 카메라 앞의 빈 곳보다 먼저거나, 카메라가 움직이는 동안
    // 쥔 자리가 굶는다.
    StartShare(world, candidates.View(), false);
    StartShare(world, heldCandidates.View(), true);
}

void TerrainGrassSystem::State::StartShare(World& world, Span<const TerrainGrassCandidate> share,
                                           bool isHeld) noexcept {
    const int32 factor = prioritized ? PrioritizedGrassFactor : 1;
    const usize maxJobs = static_cast<usize>(console.maxAsyncTasks * factor);
    const int32 maxCreated = console.maxCreatePerFrame * factor;
    // 작업 스레드가 없으면 이 자리에서 계산하므로 다시 놓는 것도 센다.
    const bool countsRefreshes = world.GcScheduler() == nullptr;
    usize shareJobs = 0;
    for (const UniquePtr<TerrainGrassJob>& job : jobs) {
        shareJobs += job->isHeld == isHeld ? 1 : 0;
    }

    const auto sectionOf =
        [&](const TerrainGrassCandidate& candidate) noexcept -> TerrainGrassSection& {
        return entries[candidate.entry]->patches[candidate.patch].sections[candidate.section];
    };
    int32 created = 0;
    for (usize index = 0; index < share.Size(); ++index) {
        const TerrainGrassCandidate& candidate = share[index];
        if (shareJobs >= maxJobs) {
            return;
        }

        // 다른 몫이 이번 Tick에 시작했다.
        if (sectionOf(candidate).job != 0) {
            continue;
        }

        const bool isCounted = !candidate.refresh || countsRefreshes;
        if (isCounted && created >= maxCreated) {
            continue;
        }

        const TerrainGrassFrame* frame = FindFrame(entries[candidate.entry]->terrain);
        if (auto started = StartJob(world, candidate, *frame, isHeld); !started) {
            // 스케줄러가 찼으면 정상이다. 다음 Tick에 다시 한다.
            if (started.Error() != ErrorCode::CapacityExceeded) {
                ReportFailure(started.Error());
                // 뒤의 후보는 해 보지 못했지만 막은 까닭이 같다.
                for (usize rest = index; rest < share.Size(); ++rest) {
                    TerrainGrassSection& section = sectionOf(share[rest]);
                    section.startError = section.job == 0 ? started.Error() : section.startError;
                }
            }

            return;
        }

        ++shareJobs;
        created += isCounted ? 1 : 0;
    }
}

Result<void> TerrainGrassSystem::State::StartJob(World& world,
                                                 const TerrainGrassCandidate& candidate,
                                                 const TerrainGrassFrame& frame,
                                                 bool isHeld) noexcept {
    TerrainGrassEntry& entry = *entries[candidate.entry];
    TerrainGrassPatch& patch = entry.patches[candidate.patch];
    TerrainGrassSection& section = patch.sections[candidate.section];
    auto made = UniquePtr<TerrainGrassJob>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TerrainGrassJob* job = made.Value().Get();
    job->id = NextSerial();
    job->terrain = entry.terrain;
    job->key = entry.key;
    job->grass = patch.grass;
    job->variety = patch.variety;
    job->section = static_cast<int32>(candidate.section);
    job->refresh = candidate.refresh;
    job->isHeld = isHeld;

    TerrainGrassPlacement& placement = job->placement;
    placement.map = patch.map;
    placement.grass = patch.grass;
    placement.rules = patch.Values().rules;
    placement.terrainScale = patch.scale;
    placement.layout = patch.layout;
    placement.section = GrassSectionAt(patch.layout, candidate.section);
    placement.haltonStart = patch.haltonStart + static_cast<uint32>(candidate.section) *
                                                    patch.layout.SectionCandidates();
    placement.seed =
        TerrainGrassSeed(patch.grass, patch.type, entry.key, placement.section, patch.variety);
    placement.componentToWorld =
        Transform(frame.toWorld.rotation,
                  frame.toWorld.TransformPoint(GrassOrigin(entry, patch.scale)), Vec3d::One());
    if (!GatherBoxes(entry, patch, candidate.section, frame, section.boxes,
                     &placement.exclusionBoxes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (TerrainGrassTypeRecord* record = types.Find(patch.type);
        record != nullptr && static_cast<usize>(patch.variety) < record->varieties.Size()) {
        Optional<ComponentBounds>& known =
            record->varieties[static_cast<usize>(patch.variety)].meshBounds;
        if (!known.HasValue()) {
            known = MeshBoundsOf(world, patch);
        }

        job->meshBounds = known;
    }

    if (auto added = jobs.TryPushBack(Move(made.Value())); !added) {
        return added;
    }

    bool isSubmitted = false;
    if (WorkerScheduler* scheduler = world.GcScheduler()) {
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            TerrainAllocator(), [job](WorkerTaskContext&) noexcept { job->Run(); });
        if (!body) {
            (void)jobs.TryPopBack();
            return Result<void>::Failure(body.Error());
        }

        auto submitted = scheduler->Submit(Move(body.Value()));
        if (submitted) {
            job->handle = Move(submitted.Value());
            isSubmitted = true;
        } else if (submitted.Error() == ErrorCode::CapacityExceeded) {
            (void)jobs.TryPopBack();
            return Result<void>::Failure(submitted.Error());
        }
    }

    if (!isSubmitted) {
        // 작업 스레드가 없는 World(시험, 도구)나 멈추는 스케줄러다.
        job->Run();
    }

    section.job = job->id;
    section.jobRevision = patch.revision;
    section.jobBoxes = section.boxes;
    section.boxesSerial = exclusionsSerial;
    entry.active = true;
    ++stats.startedJobs;
    return Result<void>::Success();
}

bool TerrainGrassSystem::State::FindJobTarget(const TerrainGrassJob& job, TerrainGrassEntry*& entry,
                                              TerrainGrassPatch*& patch,
                                              TerrainGrassSection*& section) const noexcept {
    entry = FindEntry(job.terrain, job.key);
    if (entry == nullptr) {
        return false;
    }

    for (TerrainGrassPatch& item : entry->patches) {
        const usize at = static_cast<usize>(job.section);
        if (item.grass == job.grass && item.variety == job.variety && at < item.sections.Size() &&
            item.sections[at].job == job.id) {
            patch = &item;
            section = &item.sections[at];
            return true;
        }
    }

    return false;
}

void TerrainGrassSystem::State::AcceptJobs(World& world) noexcept {
    const int32 maxAccepted = prioritized ? PrioritizedGrassFactor : 1;
    int32 viewBudget = maxAccepted;
    int32 heldBudget = maxAccepted;
    for (usize index = 0; index < jobs.Size();) {
        TerrainGrassJob& job = *jobs[index];
        int32& budget = job.isHeld ? heldBudget : viewBudget;
        ErrorCode failure = ErrorCode::None;
        if (job.handle.IsValid()) {
            auto status = job.handle.Status();
            const WorkerTaskState taskState =
                status ? status.Value().state : WorkerTaskState::Cancelled;
            if (taskState == WorkerTaskState::Pending || taskState == WorkerTaskState::Running ||
                taskState == WorkerTaskState::Completing) {
                ++index;
                continue;
            }

            if (taskState != WorkerTaskState::Succeeded) {
                failure = ErrorCode::Cancelled;
            }
        }

        TerrainGrassEntry* entry = nullptr;
        TerrainGrassPatch* patch = nullptr;
        TerrainGrassSection* section = nullptr;
        const bool isUseful = FindJobTarget(job, entry, patch, section);
        if (isUseful && !job.refresh && budget == 0) {
            // 한 프레임에 렌더러로 보내는 양을 나눈다.
            ++index;
            continue;
        }

        if (isUseful && failure == ErrorCode::None) {
            budget -= job.refresh ? 0 : 1;
            if (AcceptJob(world, job)) {
                ++stats.placedJobs;
            }
        } else {
            if (isUseful) {
                section->job = 0;
                section->error = failure;
            }

            ++stats.droppedJobs;
        }

        (void)jobs.TryRemoveAt(index);
    }
}

bool TerrainGrassSystem::State::AcceptJob(World& world, TerrainGrassJob& job) noexcept {
    TerrainGrassEntry* entry = nullptr;
    TerrainGrassPatch* patch = nullptr;
    TerrainGrassSection* section = nullptr;
    if (!FindJobTarget(job, entry, patch, section)) {
        return false;
    }

    // 넣지 못해도 기다림은 끝났다. 그러지 않으면 이 구역을 다시 놓지 않는다.
    section->job = 0;
    const TerrainGrassFrame* frame = FindFrame(job.terrain);
    if (frame == nullptr) {
        return false;
    }

    const Result<void> placed = job.error == ErrorCode::None
                                    ? PlaceSection(world, *entry, *patch, *section, job, *frame)
                                    : Result<void>::Failure(job.error);
    section->error = placed ? ErrorCode::None : placed.Error();
    if (!placed) {
        ReportFailure(placed.Error());
        if (placed.Error() == ErrorCode::OutOfMemory || placed.Error() == ErrorCode::NotReady) {
            // 다음 Tick에 다시 놓는다. NotReady는 지형 Actor의 기록을 만들지 못한 것이다.
            return false;
        }
    } else {
        failureReported = false;
    }

    // 메모리가 아닌 실패는 같은 입력이면 되풀이되므로 입력이 바뀔 때까지 다시 하지 않는다.
    section->placedRevision = section->jobRevision;
    section->placedBoxes = section->jobBoxes;
    return placed.IsOk();
}

Result<void> TerrainGrassSystem::State::PlaceSection(World& world, TerrainGrassEntry& entry,
                                                     TerrainGrassPatch& patch,
                                                     TerrainGrassSection& section,
                                                     TerrainGrassJob& job,
                                                     const TerrainGrassFrame& frame) noexcept {
    if (job.instances.Count() == 0) {
        DestroyGrassComponent(world, section.component);
        section.component = {};
        return Result<void>::Success();
    }

    if (!section.component.IsNull()) {
        return world.With<GrassInstancedStaticMeshComponent>(
            section.component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
                return value.SetInstances(Move(job.instances));
            });
    }

    auto actor = EnsureActor(world, entry, frame);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto root = world.With<TerrainGrassActor>(
        actor.Value(), [](TerrainGrassActor& value) noexcept { return value.SceneRootHandle(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto added = world.AddComponentDeferred<GrassInstancedStaticMeshComponent>(actor.Value());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const ObjectHandle component = added.Value();
    Result<void> ready = world.With<GrassInstancedStaticMeshComponent>(
        component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
            if (auto set = SetUpGrassComponent(value, patch, job.placement.seed, frame.movable,
                                               entry.holdout, console.rayTracing);
                !set) {
                return set;
            }

            if (auto set = value.SetInstances(Move(job.instances)); !set) {
                return set;
            }

            if (auto set = value.SetRelativeLocation(GrassOrigin(entry, patch.scale)); !set) {
                return set;
            }

            return value.AttachTo(root.Value());
        });
    if (ready) {
        ready = world.FinishAddingComponent(component);
    }

    if (!ready) {
        DestroyGrassComponent(world, component);
        return ready;
    }

    section.component = component;
    return Result<void>::Success();
}

Result<ObjectHandle>
TerrainGrassSystem::State::EnsureActor(World& world, TerrainGrassEntry& entry,
                                       const TerrainGrassFrame& frame) noexcept {
    TerrainGrassProxy* proxy = proxies.Find(entry.proxy);
    if (proxy == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotReady);
    }

    if (proxy->actor.IsNull()) {
        auto level = world.GetActorLevel(entry.proxy);
        if (!level) {
            return level;
        }

        SpawnParams params = SpawnParams::At(frame.toWorld, level.Value());
        params.replacesRootTransform = true;
        params.transient = true;
        auto spawned = world.SpawnActorDeferred<TerrainGrassActor>(params);
        if (!spawned) {
            return spawned;
        }

        if (frame.movable) {
            auto root = world.With<TerrainGrassActor>(
                spawned.Value(),
                [](TerrainGrassActor& actor) noexcept { return actor.SceneRootHandle(); });
            (void)world.With<SceneComponent>(root ? root.Value() : ObjectHandle{},
                                             [](SceneComponent& value) noexcept {
                                                 value.SetMobility(ComponentMobility::Movable);
                                             });
        }

        if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
            return Result<ObjectHandle>::Failure(finished.Error());
        }

        if (proxy->hidden) {
            (void)world.With<TerrainGrassActor>(
                spawned.Value(),
                [](TerrainGrassActor& actor) noexcept { return actor.SetActorHiddenInGame(true); });
        }

        proxy->actor = spawned.Value();
        proxy->actorSerial = NextSerial();
    }

    entry.actorSerial = proxy->actorSerial;
    return Result<ObjectHandle>::Success(proxy->actor);
}

void TerrainGrassSystem::State::ExpireSection(World& world) noexcept {
    if (!hasExpired) {
        return;
    }

    hasExpired = false;
    TerrainGrassSection& section =
        entries[expired.entry]->patches[expired.patch].sections[expired.section];
    DestroyGrassComponent(world, section.component);
    section.component = {};
    section.placedRevision = 0;
    section.error = ErrorCode::None;
    // 그새 도는 작업의 결과도 필요 없다.
    section.job = 0;
    ++stats.expiredSections;
}

Optional<ComponentBounds>
TerrainGrassSystem::State::MeshBoundsOf(World& world, const TerrainGrassPatch& patch) noexcept {
    Optional<ComponentBounds> bounds;
    for (const TerrainGrassSection& section : patch.sections) {
        if (section.component.IsNull()) {
            continue;
        }

        (void)world.With<GrassInstancedStaticMeshComponent>(
            section.component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
                if (value.HasLoadedMeshInfo()) {
                    bounds = value.LoadedMeshInfo().bounds;
                }
            });
        // 같은 메시이므로 하나만 보면 된다.
        break;
    }

    return bounds;
}

void TerrainGrassSystem::State::ApplyHoldout(World& world, const TerrainGrassPatch& patch,
                                             bool holdout) noexcept {
    const auto apply = [&](ObjectHandle component) noexcept {
        if (!component.IsNull()) {
            (void)world.With<GrassInstancedStaticMeshComponent>(
                component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
                    value.SetHoldout(holdout);
                });
        }
    };

    for (const TerrainGrassSection& section : patch.sections) {
        apply(section.component);
    }

    for (const ObjectHandle component : patch.retired) {
        apply(component);
    }
}

void TerrainGrassSystem::State::RetireSections(World& world, TerrainGrassPatch& patch) noexcept {
    const bool wasHidden = patch.IsHidden();
    for (TerrainGrassSection& section : patch.sections) {
        if (section.component.IsNull()) {
            continue;
        }

        // 아직 보인 적 없는 컴포넌트는 남길 까닭이 없다. 적을 메모리가 없으면 먼저 지운다.
        if (wasHidden || !patch.retired.TryPushBack(section.component)) {
            DestroyGrassComponent(world, section.component);
        }

        section.component = {};
    }
}

void TerrainGrassSystem::State::RevealSections(World& world, TerrainGrassPatch& patch) noexcept {
    for (const TerrainGrassSection& section : patch.sections) {
        if (!section.component.IsNull()) {
            (void)world.With<GrassInstancedStaticMeshComponent>(
                section.component, [](GrassInstancedStaticMeshComponent& value) noexcept {
                    value.SetVisibility(true);
                });
        }
    }

    for (const ObjectHandle component : patch.retired) {
        DestroyGrassComponent(world, component);
    }

    patch.retired.Clear();
    patch.swapError = ErrorCode::None;
}

void TerrainGrassSystem::State::ClearPatch(World& world, TerrainGrassPatch& patch) noexcept {
    for (TerrainGrassSection& section : patch.sections) {
        DestroyGrassComponent(world, section.component);
        section = TerrainGrassSection{};
    }

    for (const ObjectHandle component : patch.retired) {
        DestroyGrassComponent(world, component);
    }

    patch.retired.Clear();
}

void TerrainGrassSystem::State::ClearEntry(World& world, TerrainGrassEntry& entry) noexcept {
    for (TerrainGrassPatch& patch : entry.patches) {
        ClearPatch(world, patch);
    }

    entry.patches.Clear();
    entry.patchSource = 0;
    entry.refreshError = ErrorCode::None;
    entry.hasLoadingType = false;
    entry.hasFailedType = false;
}

void TerrainGrassSystem::State::ClearAll(World& world) noexcept {
    for (UniquePtr<TerrainGrassEntry>& entry : entries) {
        ClearEntry(world, *entry);
    }
}

void TerrainGrassSystem::State::FinishJobs() noexcept {
    for (UniquePtr<TerrainGrassJob>& job : jobs) {
        if (!job->handle.IsValid()) {
            continue;
        }

        auto revoked = job->handle.TryRevoke();
        if (!revoked || !revoked.Value()) {
            // 작업이 job의 메모리를 쓰므로 끝날 때까지 기다린다.
            (void)job->handle.Wait();
        }
    }

    jobs.Clear();
}

} // namespace rocks
