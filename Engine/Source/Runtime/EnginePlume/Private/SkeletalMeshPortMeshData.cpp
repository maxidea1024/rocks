#include "SkeletalMeshPortMeshData.h"

#include "EnginePlumeLog.h"
#include "PlumePortCompiledCalls.h"
#include "SkeletalMeshPortInstanceData.h"
#include "SkeletalMeshPortMeshFill.h"
#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortRuntime.h"
#include "SkeletalMeshPortSettings.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

// SkeletalMesh 포트의 메시 열기다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.4절 상주·LOD·영역·메시 검사, 9.21.5절 뼈 목록·초기화 3–8 — UE Init 1801–2278,
// CalculateLODIndexAndSamplingRegions 3901).
namespace rocks {

namespace {

namespace skeletal_names = skeletal_mesh_port;

// 영역 고르기 실패다(9.21.4절 1–4).
enum class RegionIssue : uint8 {
    None,
    Missing,
    NoTriangles,
    DifferentLod,
};

struct LodChoice {
    int32 lod = -1;
    RegionIssue issue = RegionIssue::None;
    // 실패한 영역 이름의 칸 번호다.
    usize region = 0;
    // 모든 영역의 쿠킹 면적 표가 비지 않음이다(영역이 없으면 뜻이 없다).
    bool allAreaWeighted = true;
};

// 메시 표본 정보에서 text 이름의 첫 영역이다(UE IndexOfRegion). 없으면 −1이다. 이름 pool이 없거나
// 찾기가 NotFound 밖의 오류(ShuttingDown 등)면 그 오류다(없음으로 바꾸지 않는다 — PUD350).
Result<int32> FindRegion(const SkeletalMesh& mesh, NamePool* pool, StringView text) noexcept {
    if (pool == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = pool->TryFind(text);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Result<int32>::Success(-1)
                                                   : Result<int32>::Failure(name.Error());
    }

    for (usize index = 0; index < mesh.samplingRegions.Size(); ++index) {
        if (mesh.samplingRegions[index].name == name.Value()) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    return Result<int32>::Success(-1);
}

// LOD와 영역을 고른다(9.21.4절 — UE CalculateLODIndexAndSamplingRegions). regions가 null이 아니면
// 영역 번호를 더한다. N은 0보다 크다.
Result<LodChoice> ChooseLod(const SkeletalMesh& mesh, const SkeletalMeshPortSettings& settings,
                            NamePool* pool, Array<int32>* regions) noexcept {
    LodChoice choice;
    const int32 count = static_cast<int32>(mesh.renderData.lods.Size());
    if (settings.samplingRegions.IsEmpty()) {
        choice.lod = settings.wholeMeshLod == -1 ? count - 1
                                                 : math::Clamp(settings.wholeMeshLod, 0, count - 1);
        return Result<LodChoice>::Success(choice);
    }

    for (usize slot = 0; slot < settings.samplingRegions.Size(); ++slot) {
        choice.region = slot;
        auto found = FindRegion(mesh, pool, settings.samplingRegions[slot].View());
        if (!found) {
            return Result<LodChoice>::Failure(found.Error());
        }

        const int32 index = found.Value();
        if (index < 0) {
            choice.issue = RegionIssue::Missing;
            return Result<LodChoice>::Success(choice);
        }

        // 쿠킹 값이 없거나(서버 프로파일) LOD를 찾지 못한 영역은 삼각형 없음과 같은 실패다.
        const auto& cooked = mesh.renderData.samplingRegions;
        const SkeletalMeshRegionSampling* region = static_cast<usize>(index) < cooked.Size()
                                                       ? &cooked[static_cast<usize>(index)]
                                                       : nullptr;
        const int32 lod = region != nullptr ? region->lod : -1;
        if (lod < 0 || lod >= count) {
            choice.issue = RegionIssue::NoTriangles;
            return Result<LodChoice>::Success(choice);
        }

        if (slot > 0 && lod != choice.lod) {
            choice.issue = RegionIssue::DifferentLod;
            return Result<LodChoice>::Success(choice);
        }

        if (region->triangles.IsEmpty()) {
            choice.issue = RegionIssue::NoTriangles;
            return Result<LodChoice>::Success(choice);
        }

        choice.lod = lod;
        choice.allAreaWeighted =
            choice.allAreaWeighted && !region->areaWeighted.probabilities.IsEmpty();
        if (regions != nullptr) {
            // 용량은 호출자가 잡았다.
            (void)regions->TryPushBack(index);
        }
    }

    return Result<LodChoice>::Success(choice);
}

// 뼈·소켓·bounds 함수 밖(삼각형·정점·UV)이면 CPU 정점이 필요하다(9.21.4절 메시 검사 3).
bool NeedsCpuVertices(StringView function) noexcept {
    constexpr StringView Safe[] = {
        skeletal_names::GetPreSkinnedLocalBounds,
        skeletal_names::GetSkinnedBoneData,
        skeletal_names::GetSkinnedBoneDataWS,
        skeletal_names::GetSkinnedBoneDataInterpolated,
        skeletal_names::GetSkinnedBoneDataWSInterpolated,
        skeletal_names::IsValidBone,
        skeletal_names::RandomBone,
        skeletal_names::GetBoneCount,
        skeletal_names::GetParentBone,
        skeletal_names::RandomFilteredBone,
        skeletal_names::GetFilteredBoneCount,
        skeletal_names::GetFilteredBone,
        skeletal_names::RandomUnfilteredBone,
        skeletal_names::GetUnfilteredBoneCount,
        skeletal_names::GetUnfilteredBone,
        skeletal_names::RandomFilteredSocket,
        skeletal_names::GetFilteredSocketCount,
        skeletal_names::GetFilteredSocketTransform,
        skeletal_names::GetFilteredSocket,
        skeletal_names::RandomFilteredSocketOrBone,
        skeletal_names::GetFilteredSocketOrBoneCount,
        skeletal_names::GetFilteredSocketOrBone,
    };
    for (const StringView safe : Safe) {
        if (safe == function) {
            return false;
        }
    }

    return true;
}

// 컴포넌트 없는 메시의 뼈 목록이다(9.21.5절 뼈 목록 — 인스턴스가 만든다). 오류: 스켈레톤 없음
// NotFound, 계층 검증·연결 실패, 할당 실패.
Result<void> BuildOwnBones(SkeletalMeshPortInstanceData& state, const SkeletalMesh& mesh,
                           ObjectRegistry& registry, Allocator& allocator) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    auto borrowed = registry.Resolve<Skeleton>(access, mesh.skeleton.Handle());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto skeleton = borrowed.Value().Get();
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    // BuildPoseSkeleton 전제(두 계층이 올바르다 — ReadSkinnedMeshShared와 같은 검사).
    if (auto valid = ValidateBoneHierarchy(mesh.bones, allocator); !valid) {
        return valid;
    }

    if (auto valid = ValidateBoneHierarchy(skeleton.Value()->bones, allocator); !valid) {
        return valid;
    }

    auto bones = SharedPtr<PoseSkeleton>::TryMake(allocator, allocator);
    if (!bones) {
        return Result<void>::Failure(bones.Error());
    }

    PoseSkeletonReport report(allocator);
    if (auto built = BuildPoseSkeleton(mesh, *skeleton.Value(), *bones.Value(), report); !built) {
        return built;
    }

    state.bones = SharedPtr<const PoseSkeleton>(Move(bones.Value()));
    return Result<void>::Success();
}

// 9.21.5절 초기화 3: 확장 bounds의 중심과 전체 크기(반 크기 × 2 — UE와 같다).
void FillBounds(SkeletalMeshPortInstanceData& state, const SkeletalMesh& mesh) noexcept {
    const MeshBounds bounds = SkeletalMeshExtendedBounds(mesh);
    const Vec3d center = (bounds.box.min + bounds.box.max) * 0.5;
    const Vec3d extents = bounds.box.max - bounds.box.min;
    state.boundsCenter = Vec3(center);
    state.boundsExtents = Vec3(extents);
}

// 9.21.4절: 영역 alias 표·필터 모드·면적 가중이다.
Result<void> FillRegions(SkeletalMeshPortInstanceData& state, const SkeletalMesh& mesh,
                         bool allAreaWeighted, Allocator& allocator) noexcept {
    const usize count = state.samplingRegions.Size();
    state.filterMode = count == 0   ? SkeletalMeshPortFilterMode::None
                       : count == 1 ? SkeletalMeshPortFilterMode::SingleRegion
                                    : SkeletalMeshPortFilterMode::MultiRegion;
    if (count == 0) {
        const auto& lod = mesh.renderData.lods[static_cast<usize>(state.lodIndex)];
        state.areaWeighted = !lod.areaWeightedSampling.probabilities.IsEmpty();
        return Result<void>::Success();
    }

    state.areaWeighted = allAreaWeighted;
    if (count < 2 || !allAreaWeighted) {
        return Result<void>::Success();
    }

    Array<float> weights(allocator);
    if (auto reserved = weights.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const int32 region : state.samplingRegions) {
        (void)weights.TryPushBack(
            mesh.renderData.samplingRegions[static_cast<usize>(region)].areaWeighted.totalWeight);
    }

    return state.regionTable.Build(weights.View());
}

} // namespace

ObjectHandle SkeletalMeshPortMeshObject(const AssetManager& manager,
                                        const SkeletalMeshPortInstanceData& state) noexcept {
    if (state.meshPath.IsEmpty()) {
        return state.lease.IsValid() ? state.lease.Object() : ObjectHandle{};
    }

    auto found = manager.FindLoadedObject(state.meshAsset, state.meshPath.View());
    return found ? found.Value() : ObjectHandle{};
}

Result<int32> SkeletalMeshPortCurrentLod(AssetManager& manager,
                                         const SkeletalMeshPortInstanceData& state,
                                         const SkeletalMeshPortSettings& settings) noexcept {
    int32 lod = -1;
    Result<void> resolved = Result<void>::Success();
    auto read = manager.With(state.lease, [&](ObjectHandle representative) noexcept {
        (void)representative;
        ObjectRegistry& registry = manager.Registry();
        auto borrowed = registry.Resolve<SkeletalMesh>(registry.OwnerAccess(), state.meshObject);
        if (!borrowed) {
            resolved = Result<void>::Failure(borrowed.Error());
            return;
        }

        auto mesh = borrowed.Value().Get();
        if (!mesh) {
            resolved = Result<void>::Failure(mesh.Error());
            return;
        }

        if (mesh.Value()->renderData.lods.IsEmpty()) {
            return;
        }

        auto choice = ChooseLod(*mesh.Value(), settings, registry.Names(), nullptr);
        if (!choice) {
            resolved = Result<void>::Failure(choice.Error());
            return;
        }

        lod = choice.Value().issue == RegionIssue::None ? choice.Value().lod : -1;
    });
    if (!read) {
        return Result<int32>::Failure(read.Error());
    }

    if (!resolved) {
        return Result<int32>::Failure(resolved.Error());
    }

    return Result<int32>::Success(lod);
}

Result<void> SkeletalMeshPortRuntime::OpenMesh(SkeletalMeshPortInstanceData& state,
                                               const PlumePortInstanceContext& context,
                                               World* world) const noexcept {
    AssetManager& manager = *state.manager;
    auto lease = manager.AcquireResidentLease(state.meshAsset);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotReady) {
            // 상주하지 않음(기본·미리보기 메시): 로드를 기다린다(경고 없음).
            RequestLoad(state);
        } else {
            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort of system {System} could not load mesh "
                         "{Mesh} ({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(lease.Error()));
        }

        return Result<void>::Success();
    }

    state.lease = Move(lease.Value());
    const ObjectHandle target = SkeletalMeshPortMeshObject(manager, state);
    // 초기화 실패(영역 고르기·영역 삼각형 수·할당)다.
    Result<void> filled = Result<void>::Success();
    // 메시 객체를 열지 못한 오류다(경로의 객체 없음·Resolve·바깥 패키지).
    Result<void> objectOpened = Result<void>::Success();
    auto opened = manager.With(state.lease, [&](ObjectHandle representative) noexcept {
        (void)representative;
        if (target.IsNull()) {
            objectOpened = Result<void>::Failure(ErrorCode::NotFound);
            return;
        }

        ObjectRegistry& registry = manager.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrowed = registry.Resolve<SkeletalMesh>(access, target);
        if (!borrowed) {
            objectOpened = Result<void>::Failure(borrowed.Error());
            return;
        }

        auto meshValue = borrowed.Value().Get();
        if (!meshValue) {
            objectOpened = Result<void>::Failure(meshValue.Error());
            return;
        }

        auto outermost = registry.GetOutermost(access, target);
        if (!outermost) {
            objectOpened = Result<void>::Failure(outermost.Error());
            return;
        }

        auto package = registry.Resolve<Package>(access, outermost.Value());
        if (!package) {
            objectOpened = Result<void>::Failure(package.Error());
            return;
        }

        auto packageValue = package.Value().Get();
        if (!packageValue) {
            objectOpened = Result<void>::Failure(packageValue.Error());
            return;
        }

        const SkeletalMesh& mesh = *meshValue.Value();
        // 메시 검사를 한 메시는 실패해도 남긴다(다음 tick이 같은 메시를 다시 검사하지 않는다).
        state.meshObject = target;
        if (mesh.renderData.lods.IsEmpty()) {
            Log::Info(LogEnginePlume,
                      "Plume port SkeletalMeshPort of system {System} has no valid LODs on mesh "
                      "{Mesh}",
                      context.instance->SystemName(), state.meshAsset);
            return;
        }

        // 메시 검사 2: LOD·영역 고르기.
        NamePool* pool = registry.Names();
        if (auto reserved = state.samplingRegions.TryReserve(settings_.samplingRegions.Size());
            !reserved) {
            filled = Move(reserved);
            return;
        }

        auto chosen = ChooseLod(mesh, settings_, pool, &state.samplingRegions);
        if (!chosen) {
            filled = Result<void>::Failure(chosen.Error());
            return;
        }

        const LodChoice& choice = chosen.Value();
        if (choice.issue != RegionIssue::None) {
            const StringView region = settings_.samplingRegions[choice.region].View();
            if (choice.issue == RegionIssue::Missing) {
                Log::Warning(LogEnginePlume,
                             "Plume port SkeletalMeshPort of system {System} is trying to use "
                             "region {Region} on mesh {Mesh}, which does not provide this region",
                             context.instance->SystemName(), region, state.meshAsset);
            } else if (choice.issue == RegionIssue::DifferentLod) {
                Log::Warning(LogEnginePlume,
                             "Plume port SkeletalMeshPort of system {System} uses regions on "
                             "different LODs of mesh {Mesh}",
                             context.instance->SystemName(), state.meshAsset);
            } else {
                Log::Warning(LogEnginePlume,
                             "Plume port SkeletalMeshPort of system {System} uses region {Region} "
                             "with no triangles on mesh {Mesh}",
                             context.instance->SystemName(), region, state.meshAsset);
            }

            filled = Result<void>::Failure(ErrorCode::InvalidArgument);
            return;
        }

        const int32 lod = choice.lod;
        // 메시 검사 3: 정점 창.
        auto vertices =
            SkinnedMeshLodVertices::Open(mesh, *packageValue.Value(), static_cast<uint32>(lod));
        if (vertices) {
            state.lod.Emplace(vertices.Value());
        } else if (vertices.Error() == ErrorCode::Unsupported) {
            if (PlumePortCallsAny(context.compiled, context.source, &NeedsCpuVertices)) {
                Log::Info(LogEnginePlume,
                          "SkeletalMesh port uses triangle or vertex functions but the mesh has "
                          "no CPU vertex data. System: {System}, Mesh: {Mesh}",
                          context.instance->SystemName(), state.meshAsset);
            }
        } else {
            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort of system {System} could not read mesh "
                         "{Mesh} LOD {Lod} ({Error})",
                         context.instance->SystemName(), state.meshAsset, lod,
                         ErrorCodeName(vertices.Error()));
            return;
        }

        // 메시 검사 4: 뼈 목록(컴포넌트 사본 것 — 짝이 맞을 때만, 아니면 인스턴스가 만든다).
        if (state.componentValid) {
            SharedPtr<const SkinnedMeshShared> copy;
            if (world != nullptr) {
                (void)world->With<SkinnedMeshComponent>(
                    state.sourceComponent, [&copy](SkinnedMeshComponent& component) noexcept {
                        copy = component.LoadedSkinnedMeshShared();
                    });
            }

            if (!copy || copy->sourceMesh != target) {
                state.waitingForCopy = true;
                Log::Info(LogEnginePlume,
                          "Plume port SkeletalMeshPort of system {System} is waiting for "
                          "component #{Component} to load mesh {Mesh}",
                          context.instance->SystemName(), state.sourceComponent.slot,
                          state.meshAsset);
                state.lod.Reset();
                return;
            }

            ROCKS_ASSERT(static_cast<usize>(lod) < copy->lods.Size());
            state.bones = SharedPtr<const PoseSkeleton>(copy, &copy->bones);
        } else if (auto built = BuildOwnBones(state, mesh, registry, *allocator_); !built) {
            if (built.Error() == ErrorCode::OutOfMemory) {
                filled = Move(built);
                return;
            }

            Log::Warning(LogEnginePlume,
                         "Plume port SkeletalMeshPort of system {System} could not build the "
                         "bone list of mesh {Mesh} ({Error})",
                         context.instance->SystemName(), state.meshAsset,
                         ErrorCodeName(built.Error()));
            state.lod.Reset();
            return;
        }

        // 메시 검사 5: 영역 삼각형 수 대조(쿠킹 값과 렌더 데이터가 어긋난 패키지 — PUD380).
        if (state.lod.HasValue()) {
            const uint32 triangles = static_cast<uint32>(state.lod->IndexCount() / 3);
            for (usize slot = 0; slot < state.samplingRegions.Size(); ++slot) {
                const usize region = static_cast<usize>(state.samplingRegions[slot]);
                if (mesh.renderData.samplingRegions[region].lodTriangleCount != triangles) {
                    Log::Warning(LogEnginePlume,
                                 "Plume port SkeletalMeshPort of system {System} region {Region} "
                                 "does not match LOD {Lod} of mesh {Mesh}",
                                 context.instance->SystemName(),
                                 settings_.samplingRegions[slot].View(), lod, state.meshAsset);
                    filled = Result<void>::Failure(ErrorCode::InvalidArgument);
                    return;
                }
            }
        }

        state.lodIndex = lod;
        if (auto regions = FillRegions(state, mesh, choice.allAreaWeighted, *allocator_);
            !regions) {
            filled = Move(regions);
            return;
        }

        FillBounds(state, mesh);
        // 메시 검사 6: 제외 뼈·필터 뼈·필터 소켓.
        filled = SkeletalMeshPortFillBones(state, settings_, pool, context.instance->SystemName(),
                                           *allocator_);
        if (filled) {
            filled = SkeletalMeshPortFillSockets(state, settings_, pool,
                                                 context.instance->SystemName(), *allocator_);
        }

        state.meshValid = static_cast<bool>(filled);
        if (state.meshValid) {
            state.renderData = &mesh.renderData;
        }
    });
    if (!opened || !objectOpened) {
        Log::Warning(LogEnginePlume,
                     "Plume port SkeletalMeshPort of system {System} could not open mesh {Mesh} "
                     "({Error})",
                     context.instance->SystemName(), state.meshAsset,
                     ErrorCodeName(!opened ? opened.Error() : objectOpened.Error()));
        state.meshValid = false;
    }

    if (!state.meshValid) {
        state.lod.Reset();
        state.lodIndex = -1;
        state.renderData = nullptr;
        state.bones = SharedPtr<const PoseSkeleton>{};
        state.samplingRegions.Clear();
    }

    return filled;
}

} // namespace rocks
