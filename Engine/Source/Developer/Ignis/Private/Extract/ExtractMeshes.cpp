#include "ExtractBentMeshes.h"
#include "ExtractParallel.h"
#include "ExtractState.h"
#include "LightmapReceiver.h"
#include "SkyTargets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/LightmapUvLodCompare.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

// 메시 단계다(Docs/Design/Ignis 14.8.4절 "원본 열기"·"메시 인스턴스" 2–5항): 메시 에셋마다 에디터
// 패키지 집합에서 열어 굽기 LOD를 빌드하고(게임 스레드), 라이트맵 UV 검사·LOD 공유 대조를
// 나눠 돌리고(scheduler), 스플라인으로 휘는 컴포넌트의 메시를 만든 뒤, 컴포넌트마다 라이트맵 조건을
// 판정해 인스턴스를 만든다.
namespace rocks::bake_extract {

namespace extract_meshes {

namespace {

// 너무 작은 해상도의 상한이다(1–3 — IGN015).
constexpr int32 SmallLightmapResolution = 3;

// 진단이 아니라 실패로 돌려줄 오류다(할당 실패). 나머지 열기·빌드 오류는 IGN032로 바꾼다.
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
}

// 에디터 객체가 담긴 패키지의 에셋 id다(없거나 찾을 수 없으면 빈 값).
AssetId AssetOfObject(EditorPackageSet& packages, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return AssetId{};
    }

    auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
    if (!outermost) {
        return AssetId{};
    }

    const EditorPackageInfo* info = packages.FindByPackage(outermost.Value());
    return info != nullptr ? info->id : AssetId{};
}

// 열린 메시에서 굽기 LOD·슬롯 머티리얼·제약 값을 읽는다.
Result<void> ReadMesh(MeshAsset& asset, const StaticMesh& mesh, const Package& package,
                      EditorPackageSet& packages, const TargetProfile& profile) noexcept {
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (mesh.sourceLods.IsEmpty()) {
        asset.empty = true;
        return Result<void>::Success();
    }

    // 쿠킹과 같은 LOD를 굽는다(LOD 그룹의 플랫폼 보정 — Docs/Design/MeshAnimationAssets 5.8.3절).
    auto adjustment = FindStaticMeshLodAdjustment(profile, *names, mesh);
    if (!adjustment) {
        return Result<void>::Failure(adjustment.Error());
    }

    if (auto built = BuildStaticMeshBakeLods(mesh, package, *names, adjustment.Value(), asset.lods);
        !built) {
        if (IsHardFailure(built.Error())) {
            return built;
        }

        asset.failure = MeshBuildFailed;
        return Result<void>::Success();
    }

    auto shapeKey = ComputeStaticMeshBakeShapeKey(packages.Registry(), packages.Access(), mesh,
                                                  adjustment.Value());
    if (!shapeKey) {
        return Result<void>::Failure(shapeKey.Error());
    }

    asset.shapeKey = shapeKey.Value();
    if (auto reserved = asset.slotMaterials.TryReserve(mesh.materialSlots.Size()); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        (void)asset.slotMaterials.TryPushBack(
            AssetOfObject(packages, mesh.materialSlots[slot].material.Handle()));
    }

    // 제약은 render 경로(빌드한 LOD의 정점·채널 수 — 14.7.3절)로 적용한다.
    Array<StaticMeshLodUvInfo> infos(asset.lods.GetAllocator());
    if (auto reserved = infos.TryReserve(asset.lods.Size()); !reserved) {
        return reserved;
    }

    for (const StaticMeshBuildResult& lod : asset.lods) {
        (void)infos.TryPushBack(StaticMeshLodUvInfo{lod.VertexCount(), lod.texCoordChannels});
    }

    const StaticMeshLightmapSettings applied =
        EnforceStaticMeshLightmapRestrictions(mesh, infos.View());
    asset.resolution = applied.lightMapResolution;
    asset.lightmapChannel = static_cast<uint32>(applied.lightMapCoordinateIndex);
    if (applied.lightMapCoordinateIndex != mesh.lightMapCoordinateIndex) {
        asset.adjusted |= AdjustedCoordinateIndex;
    }

    if (applied.lightMapResolution != mesh.lightMapResolution) {
        asset.adjusted |= AdjustedResolution;
    }

    asset.materialBounds = asset.lods[0].bounds;
    asset.shareLods = StaticMeshLodsShareStaticLighting(mesh);
    const usize lodCount = asset.lods.Size();
    if (!asset.checks.TryResize(lodCount) || !asset.checkNeeded.TryResize(lodCount) ||
        !asset.lodMismatch.TryResize(lodCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    asset.usable = true;
    return Result<void>::Success();
}

// 메시 에셋 하나를 열고 읽는다. 열 수 없거나 StaticMesh가 아니면 failure = 1이다.
Result<void> LoadMesh(EditorPackageSet& packages, const TargetProfile& profile,
                      MeshAsset& asset) noexcept {
    auto opened = packages.Open(asset.asset);
    if (!opened) {
        if (IsHardFailure(opened.Error())) {
            return Result<void>::Failure(opened.Error());
        }

        asset.failure = MeshOpenFailed;
        return Result<void>::Success();
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto representative = registry.FindChild(access, opened.Value(), "");
    auto mesh = representative ? registry.Resolve<StaticMesh>(access, representative.Value())
                               : Result<Borrow<StaticMesh>>::Failure(representative.Error());
    auto package = registry.Resolve<Package>(access, opened.Value());
    if (!mesh || !package) {
        asset.failure = MeshOpenFailed;
        return Result<void>::Success();
    }

    auto meshValue = mesh.Value().Get();
    auto packageValue = package.Value().Get();
    if (!meshValue || !packageValue) {
        asset.failure = MeshOpenFailed;
        return Result<void>::Success();
    }

    return ReadMesh(asset, *meshValue.Value(), *packageValue.Value(), packages, profile);
}

// 컴포넌트의 라이트맵 해상도다(override 반영).
int32 ResolutionOf(const ExtractState& state, const MeshComponent& component) noexcept {
    const MeshAsset& mesh = state.meshes[component.mesh];
    return StaticMeshLightmapResolution(mesh.resolution, component.overridesResolution,
                                        component.overriddenResolution);
}

// 컴포넌트가 라이트맵을 받을 수 있는지다(ISM 아님, 굽기 집합, 볼륨 강제 아님, 해상도 1–4096).
bool MayReceiveLightmap(const ExtractState& state, const MeshComponent& component) noexcept {
    return !component.skyOnly && !component.instanced && component.inBuildSet &&
           CanReceiveLightmap(component.lightmapType, state.settings.forceVolumeLightmapsOnly,
                              ResolutionOf(state, component));
}

// 굽기 집합과 관계없이 컴포넌트의 LOD 하나가 받을 수 있는 라이트맵의 해상도다. 받을 수 없으면
// 0이다.
uint32 ReceivableResolution(const ExtractState& state, const MeshComponent& component,
                            uint32 lod) noexcept {
    const MeshAsset& mesh = state.meshes[component.mesh];
    const int32 resolution = ResolutionOf(state, component);
    if (!CanReceiveLightmap(component.lightmapType, state.settings.forceVolumeLightmapsOnly,
                            resolution) ||
        mesh.lightmapChannel >= mesh.lods[lod].texCoordChannels) {
        return 0;
    }

    return static_cast<uint32>(lod == 0 ? resolution
                                        : StaticMeshLodLightmapResolution(resolution, lod));
}

// 나눠 돌릴 일 하나다: 메시의 LOD 검사(compare 거짓) 또는 LOD 0과의 대조(compare 참).
struct MeshTask {
    uint32 mesh = 0;
    uint32 lod = 0;
    bool compare = false;
};

ErrorCode RunTask(ExtractState& state, const MeshTask& task) noexcept {
    MeshAsset& mesh = state.meshes[task.mesh];
    if (task.compare) {
        auto mismatch = CompareSharedLodLightmapUvs(mesh.lods[0], mesh.lods[task.lod],
                                                    mesh.lightmapChannel, mesh.resolution);
        if (!mismatch) {
            // 채널이 없는 LOD는 대조하지 않는다(검사가 Missing으로 알린다).
            return mismatch.Error() == ErrorCode::InvalidArgument ? ErrorCode::None
                                                                  : mismatch.Error();
        }

        mesh.lodMismatch[task.lod] = mismatch.Value() ? 1 : 0;
        return ErrorCode::None;
    }

    auto checked = CheckLightmapUvs(mesh.lods[task.lod], mesh.lightmapChannel);
    if (!checked) {
        return checked.Error();
    }

    mesh.checks[task.lod] = checked.Value();
    return ErrorCode::None;
}

// 필요한 검사·대조를 모아 돌린다(scheduler가 있으면 나눠서 — 일마다 쓰는 칸이 다르다).
Result<void> RunMeshTasks(ExtractState& state) noexcept {
    Array<MeshTask> tasks(state.allocator);
    for (uint32 meshNumber = 0; meshNumber < state.meshes.Size(); ++meshNumber) {
        const MeshAsset& mesh = state.meshes[meshNumber];
        if (!mesh.usable) {
            continue;
        }

        for (uint32 lod = 0; lod < mesh.lods.Size(); ++lod) {
            if (mesh.checkNeeded[lod] != 0) {
                if (auto pushed = tasks.TryPushBack(MeshTask{meshNumber, lod, false}); !pushed) {
                    return pushed;
                }
            }

            // 공유 LOD는 LOD 0 원본에서 만든 축소 LOD다(14.8.4절 5항).
            if (mesh.shareLods && lod > 0) {
                if (auto pushed = tasks.TryPushBack(MeshTask{meshNumber, lod, true}); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return RunExtractTasks(state, tasks.Size(),
                           [&](usize index) noexcept { return RunTask(state, tasks[index]); });
}

// 컴포넌트가 쓰는 LOD 범위다(공유면 LOD 0만).
uint32 LodCountOf(const MeshAsset& mesh) noexcept {
    return mesh.shareLods ? 1u : static_cast<uint32>(mesh.lods.Size());
}

Result<void> AddMeshDiagnostics(ExtractState& state) noexcept {
    for (const MeshAsset& mesh : state.meshes) {
        if (!mesh.usable) {
            // 하늘 전용이면 컴포넌트마다 IGN036이다(DecideComponent). 빈 메시는 진단이 없다.
            if (mesh.skyOnly || mesh.empty) {
                continue;
            }

            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::MeshSourceUnavailable,
                                           IgnisDiagnosticSeverity::Error, mesh.firstUser,
                                           mesh.firstUserKey, mesh.failure);
                !added) {
                return added;
            }

            continue;
        }

        // 라이트맵 진단은 ISM이 아닌 사용자가 있을 때만이다(IG3e1 — ISM은 할당이 없다).
        if (!mesh.hasLightmapUser) {
            continue;
        }

        if (mesh.adjusted != 0) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::LightmapSettingAdjusted,
                                           IgnisDiagnosticSeverity::Warning, mesh.firstLightmapUser,
                                           mesh.firstLightmapUserKey, mesh.adjusted);
                !added) {
                return added;
            }
        }

        for (uint32 lod = 0; lod < mesh.lodMismatch.Size(); ++lod) {
            if (mesh.lodMismatch[lod] != 0) {
                if (auto added =
                        AddDiagnostic(state, IgnisDiagnosticCode::LodLightmapUvMismatch,
                                      IgnisDiagnosticSeverity::Warning, mesh.firstLightmapUser,
                                      mesh.firstLightmapUserKey, lod);
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 하늘 capture가 찍는 인스턴스의 플래그다(아니면 0). 하늘은 LOD 0만 찍는다.
uint32 SkyCaptureFlag(const ExtractState& state, const MeshComponent& component,
                      uint32 subIndex) noexcept {
    return IsSkyCaptureTarget(state, component, subIndex)
               ? BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture)
               : 0u;
}

// 하늘 전용 컴포넌트다(14.12.5절). 찍는 인스턴스만 LOD 0으로 넣는다. 라이트맵 판정과 진단은 없다.
Result<void> DecideSkyOnly(ExtractState& state, uint32 componentNumber) noexcept {
    const MeshComponent& component = state.meshComponents[componentNumber];
    const uint32 negative = BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant);
    const uint32 base =
        (component.flags & ~negative) | BakeInstanceFlagBit(BakeInstanceFlags::OccluderOnly);
    const usize count = component.instanced ? component.instanceWorlds.Size() : 1;
    for (uint32 instance = 0; instance < count; ++instance) {
        const uint32 sky = SkyCaptureFlag(state, component, instance);
        if (sky == 0) {
            continue;
        }

        InstanceRecord record;
        record.key = component.key;
        record.subIndex = instance;
        record.component = componentNumber;
        record.flags = base | sky;
        if (InstanceWorld(component, instance).Determinant() < 0.0) {
            record.flags |= negative;
        }

        if (auto pushed = state.instances.TryPushBack(record); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// ISM 컴포넌트의 가림 인스턴스와 IGN010이다(14.8.4절 IG3e1): 인스턴스마다 LOD 0 OccluderOnly
// 인스턴스 하나(할당 없음 — UE ISM은 정적 조명에 LOD 0만 쓴다). NegativeDeterminant는 인스턴스
// 행렬로 정한다. 라이트맵 진단은 내지 않는다.
Result<void> DecideInstanced(ExtractState& state, uint32 componentNumber) noexcept {
    const MeshComponent& component = state.meshComponents[componentNumber];
    const uint32 negative = BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant);
    const uint32 base =
        (component.flags & ~negative) | BakeInstanceFlagBit(BakeInstanceFlags::OccluderOnly);
    for (uint32 instance = 0; instance < component.instanceWorlds.Size(); ++instance) {
        const bool mirrored = component.instanceWorlds[instance].Determinant() < 0.0;
        InstanceRecord record;
        record.key = component.key;
        record.subIndex = instance;
        record.component = componentNumber;
        record.lod = 0;
        record.flags =
            (mirrored ? base | negative : base) | SkyCaptureFlag(state, component, instance);
        if (auto pushed = state.instances.TryPushBack(record); !pushed) {
            return pushed;
        }
    }

    // 굽기 집합 밖 컴포넌트는 어차피 가림 전용이라 IGN010을 내지 않는다.
    if (!component.inBuildSet) {
        return Result<void>::Success();
    }

    return AddDiagnostic(state, IgnisDiagnosticCode::TargetNotBakedYet,
                         IgnisDiagnosticSeverity::Info, component.component, component.key,
                         InstancedTarget);
}

// 컴포넌트 하나의 인스턴스와 진단을 만든다(14.8.4절 메시 인스턴스 3·4항 — 첫 해당 조건에서
// 멈춘다). reportedBad는 (메시, LOD)마다 IGN003이나 빈 채널의 IGN002를 이미 냈는지이고
// badBase[메시]가 그 메시 LOD 0의 자리다.
Result<void> DecideComponent(ExtractState& state, uint32 componentNumber, Array<uint8>& reportedBad,
                             const Array<usize>& badBase) noexcept {
    const MeshComponent& component = state.meshComponents[componentNumber];
    const MeshAsset& mesh = state.meshes[component.mesh];
    if (!mesh.usable) {
        // 굽는 사용자도 있으면 메시의 Error가 이미 있다.
        return mesh.skyOnly && !mesh.empty
                   ? AddDiagnostic(state, IgnisDiagnosticCode::SkyCapturePrimitiveSkipped,
                                   IgnisDiagnosticSeverity::Warning, component.component,
                                   component.key, SkyMeshUnavailable)
                   : Result<void>::Success();
    }

    if (component.skyOnly) {
        return DecideSkyOnly(state, componentNumber);
    }

    if (component.instanced) {
        return DecideInstanced(state, componentNumber);
    }

    uint32 flags = component.flags;
    // 1) 굽기 집합 밖: 가림·반사만(할당 없음, 라이트맵 진단 없음).
    // 2) 볼륨 라이트맵 강제: 할당 없음, 라이트맵 진단 없음.
    bool receives = true;
    if (!component.inBuildSet) {
        flags |= BakeInstanceFlagBit(BakeInstanceFlags::OccluderOnly);
        receives = false;
    } else if (component.lightmapType == LightmapType::ForceVolumetric ||
               state.settings.forceVolumeLightmapsOnly) {
        flags |= BakeInstanceFlagBit(BakeInstanceFlags::ForceVolumetric);
        receives = false;
    }

    // 3)–6) 해상도 판정.
    const int32 resolution = ResolutionOf(state, component);
    if (receives) {
        if (resolution < 0 || resolution > MaxLightmapResolution) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::LightmapResolutionOutOfRange,
                                           IgnisDiagnosticSeverity::Error, component.component,
                                           component.key,
                                           static_cast<uint64>(static_cast<int64>(resolution)));
                !added) {
                return added;
            }

            receives = false;
        } else if (resolution == 0) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::LightmapUvMissing,
                                           IgnisDiagnosticSeverity::Warning, component.component,
                                           component.key, MissingResolution);
                !added) {
                return added;
            }

            receives = false;
        } else if (resolution <= SmallLightmapResolution) {
            if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::LightmapResolutionTooSmall,
                                           IgnisDiagnosticSeverity::Warning, component.component,
                                           component.key, static_cast<uint64>(resolution));
                !added) {
                return added;
            }
        }
    }

    bool missingChannel = false;
    const uint32 lodCount = LodCountOf(mesh);
    for (uint32 lod = 0; lod < lodCount; ++lod) {
        InstanceRecord record;
        record.key = component.key;
        record.component = componentNumber;
        record.lod = lod;
        record.flags = lod == 0 ? flags | SkyCaptureFlag(state, component, 0) : flags;
        record.receivableResolution = ReceivableResolution(state, component, lod);
        if (receives) {
            // 5) 좌표 번호 채널이 없는 LOD는 가림·반사만이다. 7) 겹침·범위 밖은 굽고 알린다.
            const LightmapUvCheck& check = mesh.checks[lod];
            if (check.status == LightmapUvCheckStatus::Missing) {
                missingChannel = true;
            } else {
                record.resolution = record.receivableResolution;
                // 휘어도 UV는 같으므로 곧은 메시의 자리에 적는다.
                const uint32 checkedMesh =
                    mesh.straightMesh == MeshAsset::NotBent ? component.mesh : mesh.straightMesh;
                uint8& reported = reportedBad[badBase[checkedMesh] + lod];
                if (check.status == LightmapUvCheckStatus::NoArea && reported == 0) {
                    reported = 1;
                    if (auto added =
                            AddDiagnostic(state, IgnisDiagnosticCode::LightmapUvMissing,
                                          IgnisDiagnosticSeverity::Warning, mesh.firstLightmapUser,
                                          mesh.firstLightmapUserKey, MissingArea);
                        !added) {
                        return added;
                    }
                }

                if (check.status == LightmapUvCheckStatus::Bad && reported == 0) {
                    reported = 1;
                    const uint64 detail =
                        (static_cast<uint64>(check.overlapCount) << DiagnosticCauseShift) |
                        static_cast<uint64>(check.outOfBoundsCount);
                    if (auto added =
                            AddDiagnostic(state, IgnisDiagnosticCode::LightmapUvOverlap,
                                          IgnisDiagnosticSeverity::Warning, mesh.firstLightmapUser,
                                          mesh.firstLightmapUserKey, detail);
                        !added) {
                        return added;
                    }
                }
            }
        }

        if (auto pushed = state.instances.TryPushBack(record); !pushed) {
            return pushed;
        }
    }

    if (missingChannel) {
        return AddDiagnostic(state, IgnisDiagnosticCode::LightmapUvMissing,
                             IgnisDiagnosticSeverity::Warning, component.component, component.key,
                             MissingChannel);
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_meshes

Result<void> ResolveMeshes(ExtractState& state) noexcept {
    // 1) 메시 에셋마다 열고 빌드한다(게임 스레드 — 에디터 객체·패키지 bulk).
    for (MeshAsset& mesh : state.meshes) {
        if (auto loaded = extract_meshes::LoadMesh(state.packages, state.profile, mesh); !loaded) {
            return loaded;
        }
    }

    // 2) 라이트맵을 받을 수 있는 컴포넌트가 쓰는 (메시, LOD)만 검사한다.
    for (const MeshComponent& component : state.meshComponents) {
        MeshAsset& mesh = state.meshes[component.mesh];
        if (!mesh.usable || !extract_meshes::MayReceiveLightmap(state, component)) {
            continue;
        }

        for (uint32 lod = 0; lod < extract_meshes::LodCountOf(mesh); ++lod) {
            mesh.checkNeeded[lod] = 1;
        }
    }

    if (auto ran = extract_meshes::RunMeshTasks(state); !ran) {
        return ran;
    }

    if (auto added = extract_meshes::AddMeshDiagnostics(state); !added) {
        return added;
    }

    // 3) 스플라인으로 휘는 컴포넌트는 휜 메시로 바꾼다.
    if (auto bent = BendMeshes(state); !bent) {
        return bent;
    }

    // 4) 컴포넌트마다 인스턴스를 만든다. IGN003은 (메시, LOD)마다 한 번이다.
    Array<usize> badBase(state.allocator);
    usize badCount = 0;
    if (auto reserved = badBase.TryReserve(state.meshes.Size()); !reserved) {
        return reserved;
    }

    for (const MeshAsset& mesh : state.meshes) {
        (void)badBase.TryPushBack(badCount);
        badCount += mesh.lods.Size();
    }

    Array<uint8> reportedBad(state.allocator);
    if (auto resized = reportedBad.TryResize(badCount); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < state.meshComponents.Size(); ++index) {
        if (auto decided = extract_meshes::DecideComponent(state, index, reportedBad, badBase);
            !decided) {
            return decided;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
