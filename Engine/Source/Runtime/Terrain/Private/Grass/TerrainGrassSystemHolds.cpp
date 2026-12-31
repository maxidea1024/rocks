// 쥔 자리의 판정(Docs/Design/Terrain 6.8.8절): 카메라를 그 자리로 옮기면 grass가 보이는가.
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.generated.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "TerrainGrassGeometry.h"
#include "TerrainGrassSystemState.h"

#include <World/World.h>
#include <WorldIntegration/Rendering/RenderPrimitiveReadiness.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/WantsRenderScenePrimitive.h>

namespace rocks {

void TerrainGrassSystem::State::JudgeHolds(World& world) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene != nullptr && scene->Connection() == nullptr) {
        scene = nullptr;
    }

    for (TerrainGrassHoldItem& hold : holds->Items()) {
        TerrainGrassHoldJudgement judgement;
        // 읽지 못한 component가 이 자리에 있을 수 있다.
        judgement.isWaiting = readAll || !notes.IsEmpty();
        judgement.error = framesError;
        for (const UniquePtr<TerrainGrassEntry>& entry : entries) {
            JudgeEntry(world, scene, *entry, hold.location, judgement);
        }

        hold.state =
            judgement.isWaiting ? TerrainGrassHoldState::Loading : TerrainGrassHoldState::Ready;
        hold.error = judgement.error;
    }
}

void TerrainGrassSystem::State::JudgeEntry(World& world, const RenderSceneSubsystem* scene,
                                           const TerrainGrassEntry& entry, const Vec3d& location,
                                           TerrainGrassHoldJudgement& out) noexcept {
    const TerrainGrassFrame* frame = FindFrame(entry.terrain);
    if (frame == nullptr || !frame->enabled) {
        return;
    }

    const auto local = frame->toWorld.TryInverseTransformPoint(location);
    if (!local) {
        return;
    }

    // 종류의 거리를 모르므로 멀어도 센다.
    out.isWaiting = out.isWaiting || entry.hasLoadingType;
    if (entry.hasFailedType) {
        out.Note(ErrorCode::DependencyFailed);
    }

    const Span<const Vec3d> view(&local.Value(), 1);
    const bool isNear =
        GrassDistance(GrassBox(entry, entry.patchScale, 1, IntVec2{}), view) <= entry.farthestCull;
    // 한 번도 맞추지 못했으면 거리를 모른다.
    if (entry.refreshError != ErrorCode::None && (isNear || entry.patchSource == 0)) {
        out.Note(entry.refreshError);
    }

    if (!isNear) {
        return;
    }

    for (const TerrainGrassPatch& patch : entry.patches) {
        for (usize index = 0; index < patch.sections.Size(); ++index) {
            // 만드는 거리의 여유 띠는 심되 기다리지 않는다.
            if (GrassDistance(GrassSectionBox(entry, patch, index), view) <=
                patch.endCullDistance) {
                JudgeSection(world, scene, patch, patch.sections[index], out);
            }
        }
    }
}

void TerrainGrassSystem::State::JudgeSection(World& world, const RenderSceneSubsystem* scene,
                                             const TerrainGrassPatch& patch,
                                             const TerrainGrassSection& section,
                                             TerrainGrassHoldJudgement& out) noexcept {
    if (patch.IsHidden()) {
        // 앞 구역과 자리를 바꿀 때까지 보이지 않는다. 바꾸는 데 필요한 구역이 실패했으면 더
        // 기다리지 않는다.
        out.isWaiting = out.isWaiting || patch.swapError == ErrorCode::None;
        out.Note(patch.swapError);
    }

    out.Note(section.error);
    out.Note(section.startError);
    if (!section.WasPlaced()) {
        out.isWaiting = out.isWaiting ||
                        (section.error == ErrorCode::None && section.startError == ErrorCode::None);
        return;
    }

    if (section.component.IsNull() || scene == nullptr) {
        return;
    }

    (void)world.With<GrassInstancedStaticMeshComponent>(
        section.component, [&](GrassInstancedStaticMeshComponent& value) noexcept {
            // 숨긴 지형의 grass는 장면에 들지 않으므로 물으면 끝나지 않는다.
            if (!WantsRenderScenePrimitive(value)) {
                return;
            }

            const RenderPrimitiveId primitive{value.RenderPrimitiveSlot()};
            if (primitive.IsNull()) {
                // 다시 만들기로 한 것이 아니면 만들지 못한 것이고, 저절로 다시 하지 않는다.
                if (value.IsSystemStateDirty(SystemStateKind::Render)) {
                    out.isWaiting = true;
                } else {
                    out.Note(ErrorCode::DependencyFailed);
                }

                return;
            }

            const RenderPrimitiveReadiness ready = scene->PrimitiveReadiness(primitive);
            out.isWaiting = out.isWaiting || !ready.IsSettled();
            // 기본 머티리얼로 그리는지는 그려질 때만 정해진다.
            if (ready.error != ErrorCode::None ||
                (ready.state == RenderPrimitiveReadinessState::Drawn &&
                 ready.usesDefaultMaterial)) {
                out.Note(ErrorCode::DependencyFailed);
            }
        });
}

} // namespace rocks
