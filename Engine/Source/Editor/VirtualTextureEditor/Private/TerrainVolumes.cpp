// 지형의 가상 텍스처 볼륨 만들기(Docs/Design/VirtualTexture 9.1.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsTexts.h"
#include "EditedVirtualTexture.h"
#include "RevertScope.h"
#include "TerrainVolumes.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureEditorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Localization/Loc.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <VirtualTextureEditor/VirtualTextureVolumeBounds.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <World/EntityRef.h>
#include <World/World.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.generated.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace {

// 실행 취소 메뉴에 보이는 이름이다.
constexpr StringView TerrainVolumesTitle("Create Virtual Texture Volumes");

constexpr TextLiteral TerrainVolumesName =
    Loc("VirtualTextureEditor.TerrainVolumes.Create", "Create Volumes");
constexpr TextLiteral TerrainVolumesToolTip =
    Loc("VirtualTextureEditor.TerrainVolumes.CreateTip",
        "Create a volume that covers this terrain for each virtual texture in Draw In Virtual "
        "Textures that has no volume in the level.");
constexpr TextLiteral TerrainVolumesFailed =
    Loc("VirtualTextureEditor.TerrainVolumes.Failed",
        "The virtual texture volumes could not be created. Nothing was changed.");
constexpr TextLiteral TerrainVolumesPartlyChanged =
    Loc("VirtualTextureEditor.TerrainVolumes.PartlyChanged",
        "The virtual texture volumes could not be created or undone. Some volumes may remain.");
constexpr TextLiteral TerrainVolumesRefused =
    Loc("VirtualTextureEditor.TerrainVolumes.Refused", "No volume was created. {Reason}");
constexpr TextLiteral TerrainVolumesUnread =
    Loc("VirtualTextureEditor.TerrainVolumes.Unread",
        "{Count, plural, one {# virtual texture} other {# virtual textures}} could not be read "
        "and got no volume.");
constexpr TextLiteral TerrainVolumesUnaligned =
    Loc("VirtualTextureEditor.TerrainVolumes.Unaligned",
        "{Count, plural, one {# virtual texture is} other {# virtual textures are}} too small to "
        "give every terrain vertex a texel. Increase the Tile Count, turn on Snap Bounds To "
        "Terrain in the volume and press Set Bounds.");

// 만들 볼륨 하나다. 실행 취소 기록의 준비 단계가 읽는다.
struct TerrainVolumePlan {
    AssetId texture;
    // 볼륨의 레벨을 기준으로 한 지형의 주 Actor다. 만드는 동안 산다.
    const EntityRef* terrain = nullptr;
    // texel을 지형의 정점에 맞춰 볼 것인지다.
    bool snaps = false;
};

// 값의 가운데가 정점 위에 와야 하는 내용인지다.
bool StoresVertexValues(VirtualTextureContent content) noexcept {
    return content == VirtualTextureContent::WorldHeight ||
           content == VirtualTextureContent::Displacement;
}

bool IsGone(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle ||
           error == ErrorCode::NotFound;
}

// terrain의 목록에서 볼륨이 없는 것을 목록의 차례로 out에 넣는다.
Result<void> ListMissingTextures(World& world, ObjectHandle terrain, Array<AssetId>& out) noexcept {
    auto* const scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto listed = world.With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
        for (const SoftObjectRef<Object>& texture : proxy.virtualTextures) {
            if (texture.asset.IsNull() || out.Contains(texture.asset)) {
                continue;
            }

            if (auto added = out.TryPushBack(texture.asset); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
    const Span<const ObjectHandle> volumes = scene->VirtualTextureVolumeComponents();
    for (usize index = 0; listed && index < volumes.Size() && !out.IsEmpty(); ++index) {
        auto removed = world.With<VirtualTextureVolumeComponent>(
            volumes[index], [&out](VirtualTextureVolumeComponent& volume) noexcept {
                for (usize at = 0; at < out.Size(); ++at) {
                    if (out[at] == volume.VirtualTexture().asset) {
                        return out.TryRemoveAt(at, 1);
                    }
                }

                return Result<void>::Success();
            });
        // World를 거치지 않고 부순 볼륨은 목록에 남을 수 있다. 없는 볼륨으로 친다.
        if (!removed && !IsGone(removed.Error())) {
            listed = Move(removed);
        }
    }

    return listed;
}

Result<ObjectHandle> VolumeComponentOf(World& world, ObjectHandle actor) noexcept {
    return world.With<VirtualTextureVolume>(actor, [](VirtualTextureVolume& volume) noexcept {
        return Result<ObjectHandle>::Success(volume.VirtualTextureVolumeComponentHandle());
    });
}

// Actor의 생성을 마치기 전에 값을 넣는다. user는 TerrainVolumePlan이다.
Result<void> PrepareTerrainVolume(World& world, ObjectHandle actor, void* user) noexcept {
    const auto& plan = *static_cast<const TerrainVolumePlan*>(user);
    auto component = VolumeComponentOf(world, actor);
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    return world.With<VirtualTextureVolumeComponent>(
        component.Value(), [&plan](VirtualTextureVolumeComponent& volume) noexcept {
            SoftObjectRef<RuntimeVirtualTexture> texture(VirtualTextureEditorAllocator());
            auto set = texture.TryAssign(plan.texture, StringView());
            if (set) {
                set = volume.SetVirtualTexture(texture);
            }

            if (set) {
                set = volume.SetBoundsAlignActor(*plan.terrain);
            }

            volume.SetSnapsBoundsToTerrain(plan.snaps);
            return set;
        });
}

// 만든 볼륨을 지형에 맞춘다. 정점에 맞출 수 없으면 맞추지 않은 범위로 놓는다. 생성의 기록이 값을
// 담으므로 맞추기를 끄는 것은 따로 기록하지 않는다.
Result<void> FitTerrainVolume(World& world, EditorPackageSet& packages, ObjectHandle actor,
                              bool snaps, TerrainVolumeOutcome& outcome) noexcept {
    auto component = VolumeComponentOf(world, actor);
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    auto fit = VirtualTextureVolumeBounds::Set(world, packages, component.Value());
    const bool fails = snaps && fit && fit.Value().problem == VirtualTextureVolumeProblem::None &&
                       !(fit.Value().coversBounds && fit.Value().hasTexelPerVertex);
    if (fails) {
        ++outcome.unaligned;
        auto turnedOff = world.With<VirtualTextureVolumeComponent>(
            component.Value(), [](VirtualTextureVolumeComponent& volume) noexcept {
                volume.SetSnapsBoundsToTerrain(false);
            });
        if (!turnedOff) {
            return turnedOff;
        }

        fit = VirtualTextureVolumeBounds::Set(world, packages, component.Value());
    }

    if (!fit) {
        return Result<void>::Failure(fit.Error());
    }

    outcome.problem = fit.Value().problem;
    outcome.unreadMeshes = math::Max(outcome.unreadMeshes, fit.Value().unreadMeshes);
    return Result<void>::Success();
}

// 읽을 수 있는 가상 텍스처의 계획을 out에 넣는다.
Result<void> PlanTerrainVolumes(World& world, EditorPackageSet& packages, ObjectHandle terrain,
                                const EntityRef& terrainRef, Array<TerrainVolumePlan>& out,
                                TerrainVolumeOutcome& outcome) noexcept {
    Array<AssetId> missing(VirtualTextureEditorAllocator());
    if (auto listed = ListMissingTextures(world, terrain, missing); !listed) {
        return listed;
    }

    for (const AssetId texture : missing) {
        const auto values = ReadEditedVirtualTexture(packages, texture);
        if (!values) {
            Log::Warning(LogVirtualTextureEditor,
                         "No volume was created for the virtual texture {Asset} because it could "
                         "not be read: {Error}",
                         texture, ErrorCodeName(values.Error()));
            ++outcome.unreadTextures;
            continue;
        }

        auto added = out.TryPushBack(
            TerrainVolumePlan{texture, &terrainRef, StoresVertexValues(values.Value().content)});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SpawnTerrainVolumes(World& world, TransactionHistory& history,
                                 EditorPackageSet& packages, ObjectHandle level,
                                 Array<TerrainVolumePlan>& plans,
                                 TerrainVolumeOutcome& outcome) noexcept {
    SpawnParams params;
    params.level = level;
    Array<ActorSpawn> spawns(VirtualTextureEditorAllocator());
    Array<ObjectHandle> actors(VirtualTextureEditorAllocator());
    auto listed = actors.TryResize(plans.Size());
    for (usize index = 0; listed && index < plans.Size(); ++index) {
        listed = spawns.TryPushBack(ActorSpawn{ObjectTypeIdOf<VirtualTextureVolume>(),
                                               &params,
                                               {&PrepareTerrainVolume, &plans[index]}});
    }

    if (listed) {
        listed = SpawnActorsRecorded(history, world, spawns.View(), actors.View());
    }

    for (usize index = 0;
         listed && index < plans.Size() && outcome.problem == VirtualTextureVolumeProblem::None;
         ++index) {
        listed = FitTerrainVolume(world, packages, actors[index], plans[index].snaps, outcome);
    }

    outcome.created = static_cast<uint32>(plans.Size());
    return listed;
}

} // namespace

ObjectHandle TerrainVolumes::FindTerrain(World& world, ObjectHandle proxy) noexcept {
    const auto guid = world.With<TerrainProxy>(proxy, [](TerrainProxy& found) noexcept {
        return Result<Guid>::Success(found.terrainGuid);
    });
    const auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        guid && subsystem != nullptr ? subsystem->FindInfo(guid.Value()) : nullptr;
    return info != nullptr ? info->Owner() : ObjectHandle{};
}

bool TerrainVolumes::CanCreate(World& world, ObjectHandle terrain) noexcept {
    Array<AssetId> missing(VirtualTextureEditorAllocator());
    return ListMissingTextures(world, terrain, missing) && !missing.IsEmpty();
}

TerrainVolumeOutcome TerrainVolumes::Create(World& world, TransactionHistory& history,
                                            EditorPackageSet& packages,
                                            ObjectHandle terrain) noexcept {
    TerrainVolumeOutcome outcome;
    const auto fail = [&outcome](ErrorCode error) noexcept {
        Log::Error(LogVirtualTextureEditor,
                   "The virtual texture volumes of a terrain could not be created: {Error}",
                   ErrorCodeName(error));
        outcome = TerrainVolumeOutcome();
        outcome.failure = error;
    };

    auto level = world.GetActorLevel(terrain);
    if (!level) {
        fail(level.Error());
        return outcome;
    }

    auto terrainRef = world.MakeEntityRef(VirtualTextureEditorAllocator(), terrain, level.Value());
    if (!terrainRef) {
        fail(terrainRef.Error());
        return outcome;
    }

    Array<TerrainVolumePlan> plans(VirtualTextureEditorAllocator());
    if (auto planned =
            PlanTerrainVolumes(world, packages, terrain, terrainRef.Value(), plans, outcome);
        !planned) {
        fail(planned.Error());
        return outcome;
    }

    if (plans.IsEmpty()) {
        return outcome;
    }

    TransactionScope scope(history, TerrainVolumesTitle);
    if (!scope.IsOpen()) {
        // 까닭은 범위가 남겼다.
        outcome = TerrainVolumeOutcome();
        outcome.failure = ErrorCode::Busy;
        return outcome;
    }

    if (auto made = SpawnTerrainVolumes(world, history, packages, level.Value(), plans, outcome);
        !made) {
        fail(made.Error());
    }

    if (outcome.failure == ErrorCode::None &&
        outcome.problem == VirtualTextureVolumeProblem::None) {
        return outcome;
    }

    outcome.created = 0;
    if (!RevertScope(history, scope, TerrainVolumesTitle)) {
        // 볼륨을 놓을 수 없는 까닭보다 남은 것이 있다는 말이 먼저다.
        outcome.failure =
            outcome.failure == ErrorCode::None ? ErrorCode::DependencyFailed : outcome.failure;
        outcome.isPartlyChanged = true;
    }

    return outcome;
}

Text TerrainVolumes::Message(const TerrainVolumeOutcome& outcome) noexcept {
    if (outcome.failure != ErrorCode::None) {
        return Text(outcome.isPartlyChanged ? TerrainVolumesPartlyChanged : TerrainVolumesFailed);
    }

    if (outcome.problem != VirtualTextureVolumeProblem::None) {
        const Text reason = VolumeProblemText(outcome.problem);
        return TerrainVolumesRefused.Format({{"Reason", reason}});
    }

    Text message;
    if (outcome.unreadTextures != 0) {
        message = TerrainVolumesUnread.Format({{"Count", outcome.unreadTextures}});
    }

    if (outcome.unaligned != 0) {
        message = AddTextLine(Move(message),
                              TerrainVolumesUnaligned.Format({{"Count", outcome.unaligned}}));
    }

    if (outcome.unreadMeshes != 0) {
        message = AddTextLine(Move(message), UnreadMeshesText(outcome.unreadMeshes));
    }

    return message;
}

Text TerrainVolumes::Name() noexcept {
    return Text(TerrainVolumesName);
}

Text TerrainVolumes::ToolTip() noexcept {
    return Text(TerrainVolumesToolTip);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
