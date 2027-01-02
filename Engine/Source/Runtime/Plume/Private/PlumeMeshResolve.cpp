#include <Plume/PlumeMeshResolve.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeMeshMaterialSwap.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <Plume/PlumeMeshRendererSettings.h>
#include <Plume/PlumeMeshRendererSetup.h>
#include <Plume/PlumeMeshWarnedSet.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeUserObjectReader.h>

#include "PlumeLog.h"

namespace rocks {

namespace {

// LOD 범위다(lodCount 0이면 그리지 않음).
struct MeshLodRange {
    PlumeMeshLodSelection selection = PlumeMeshLodSelection::Fixed;
    int32 first = 0;
    int32 count = 0;
};

// 원소 element의 User 객체다(리더가 없으면 빈 handle).
ObjectHandle ResolveUserObject(const PlumeMeshResolveInput& input, PlumeMeshUserObjectKind kind,
                               usize element) noexcept {
    if (input.userObjects == nullptr) {
        return ObjectHandle{};
    }

    return input.userObjects->Read(input.users, input.userIndices,
                                   PlumeMeshUserObjectIndex(*input.settings, kind, element));
}

// 찾지 못한 메시를 경고한다(warned가 있으면 메시마다 한 번). 오류: OutOfMemory.
Result<void> ResolveWarnMesh(const PlumeMeshResolveInput& input, ObjectHandle mesh,
                             PlumeMeshRenderInfoStatus status, usize element) noexcept {
    if (input.warned != nullptr) {
        auto first = input.warned->FirstMesh(mesh);
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        if (!first.Value()) {
            return Result<void>::Success();
        }
    }

    if (status == PlumeMeshRenderInfoStatus::NoRenderData) {
        Log::Warning(LogPlume,
                     "Plume static mesh {Slot}:{Generation} has no render data; mesh {Index} of "
                     "{Label} is skipped",
                     mesh.slot, mesh.generation, element, input.label);
    } else {
        Log::Warning(LogPlume,
                     "Plume static mesh {Slot}:{Generation} is not a live static mesh; mesh "
                     "{Index} of {Label} is skipped",
                     mesh.slot, mesh.generation, element, input.label);
    }

    return Result<void>::Success();
}

// User 메시가 Found면 그것, 아니면 explicit 메시가 Found면 그것이다(UE
// ResolveRenderableMeshInternal). 둘 다 아니면 빈 handle이다. info는 고른 메시의 정보다.
// 오류: lookup 오류, OutOfMemory(경고 목록).
Result<ObjectHandle> ResolvePickMesh(const PlumeMeshResolveInput& input, usize element,
                                     PlumeMeshRenderInfo& info) noexcept {
    const ObjectHandle candidates[] = {
        ResolveUserObject(input, PlumeMeshUserObjectKind::Mesh, element),
        input.settings->meshes[element].mesh};
    for (const ObjectHandle candidate : candidates) {
        if (candidate.IsNull()) {
            continue;
        }

        auto found = input.lookup->Find(candidate, info);
        if (!found) {
            return Result<ObjectHandle>::Failure(found.Error());
        }

        if (found.Value() == PlumeMeshRenderInfoStatus::Found) {
            return Result<ObjectHandle>::Success(candidate);
        }

        if (auto warned = ResolveWarnMesh(input, candidate, found.Value(), element); !warned) {
            return Result<ObjectHandle>::Failure(warned.Error());
        }
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// lodMode 표(10.17.6절)의 LOD 범위다. m = minLod, n = lodCount. 범위가 [0, n) 밖이거나 비면 count
// 0이다(UE LODIndex = INDEX_NONE).
MeshLodRange ResolveLodRange(const PlumeMeshEntrySettings& entry,
                             const PlumeMeshRenderInfo& info) noexcept {
    // 편집 가능한 int32 값끼리 더하므로 int64로 계산한다(넘침 없이 범위 밖 → count 0).
    const int64 m = info.minLod;
    const int64 n = info.lodCount;
    MeshLodRange range;
    int64 first = m;
    int64 last = n;
    switch (entry.lodMode) {
    case PlumeMeshLodMode::LodLevel:
        first = math::Max(static_cast<int64>(entry.lodLevel), m);
        last = first + 1;
        break;
    case PlumeMeshLodMode::LodBias:
        first = math::Max(m + entry.lodBias, static_cast<int64>(0));
        last = first + 1;
        break;
    case PlumeMeshLodMode::ByComponentBounds:
        range.selection = PlumeMeshLodSelection::ObjectBounds;
        break;
    case PlumeMeshLodMode::ComponentOrigin:
        range.selection = PlumeMeshLodSelection::ObjectOrigin;
        break;
    case PlumeMeshLodMode::PerParticle:
        range.selection = PlumeMeshLodSelection::PerParticle;
        if (entry.useLodRange) {
            // UE는 끝을 max(LODRange.Y, Num)으로 정해 줄이지 못한다(PUD237 — Rocks는 min).
            first = math::Max(static_cast<int64>(entry.lodRange.x), m);
            last = math::Min(static_cast<int64>(entry.lodRange.y), n);
        }
        break;
    default:
        platform::Fatal("Plume mesh LOD mode has an unknown value");
    }

    // firstLod는 int32 범위로 자른 계산 값이다(범위 밖이면 count 0이라 그리지 않는다).
    range.first =
        static_cast<int32>(math::Clamp(first, static_cast<int64>(NumericLimits<int32>::Min()),
                                       static_cast<int64>(NumericLimits<int32>::Max())));
    if (first < 0 || last > n || last <= first) {
        range.count = 0;
        return range;
    }

    range.count = static_cast<int32>(last - first);
    return range;
}

// 슬롯 머티리얼에 덮어쓰기를 적용한다(UE ApplyMaterialOverrides — User가 먼저, 쓰지 않는 슬롯은
// 건너뜀). 오류: OutOfMemory(경고 목록).
Result<void> ResolveOverrides(const PlumeMeshResolveInput& input, const PlumeMeshRenderInfo& info,
                              Array<ObjectHandle>& materials) noexcept {
    const PlumeMeshRendererSettings& settings = *input.settings;
    if (!settings.enableMaterialOverrides) {
        return Result<void>::Success();
    }

    const usize limit = math::Min(settings.overrides.Size(), info.slots.Size());
    for (usize slot = 0; slot < limit; ++slot) {
        if (!info.slots[slot].used) {
            continue;
        }

        const ObjectHandle user = ResolveUserObject(input, PlumeMeshUserObjectKind::Material, slot);
        if (!user.IsNull()) {
            if (input.lookup->IsMaterial(user)) {
                materials[slot] = user;
                continue;
            }

            bool warn = true;
            if (input.warned != nullptr) {
                auto first = input.warned->FirstNonMaterial(user);
                if (!first) {
                    return Result<void>::Failure(first.Error());
                }

                warn = first.Value();
            }

            if (warn) {
                const usize element =
                    PlumeMeshUserObjectIndex(settings, PlumeMeshUserObjectKind::Material, slot);
                Log::Warning(LogPlume,
                             "Plume user parameter {Name} does not hold a material; override "
                             "{Index} of {Label} uses its explicit material or the mesh material",
                             input.userObjects->NameAt(element), slot, input.label);
            }
        }

        const ObjectHandle explicitMaterial = settings.overrides[slot].material;
        if (!explicitMaterial.IsNull()) {
            materials[slot] = explicitMaterial;
        }
    }

    return Result<void>::Success();
}

// 덮어쓰기를 푼 슬롯 머티리얼에 static bool 바꿈을 건다(UE ApplyMaterialOverrides 끝의
// MICOverrideMaterials — 10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b). 같은 원본이 둘이면 앞
// 것이다(쿠킹이 같은 원본을 한 번만 넣는다).
void ResolveStaticSwitches(const PlumeMeshRendererSettings& settings,
                           Array<ObjectHandle>& materials) noexcept {
    for (ObjectHandle& material : materials) {
        if (material.IsNull()) {
            continue;
        }

        for (const PlumeMeshMaterialSwap& swap : settings.staticSwitchMaterials) {
            if (swap.original == material) {
                material = swap.replacement;
                break;
            }
        }
    }
}

// LOD 구간의 화면 크기를 entry에 복사한다(10.21-Pu7eRenderConnection.ko.md 10.21.5절). lookup이
// 계약(Found면 LOD마다 값)을 어기면 Fatal이다. 오류: OutOfMemory.
Result<void> ResolveLodValues(const PlumeMeshRenderInfo& info, const MeshLodRange& range,
                              PlumeMeshEntry& entry) noexcept {
    if (info.lodScreenSizes.Size() != static_cast<usize>(info.lodCount)) {
        platform::Fatal("Plume mesh render info lookup returned LOD screen sizes that do not match "
                        "its LOD count");
    }

    if (range.count <= 0) {
        return Result<void>::Success();
    }

    const usize first = static_cast<usize>(range.first);
    const usize count = static_cast<usize>(range.count);
    if (auto reserved = entry.screenSizes.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize lod = first; lod < first + count; ++lod) {
        (void)entry.screenSizes.TryPushBack(info.lodScreenSizes[lod]);
    }

    return Result<void>::Success();
}

// 원소 element를 풀어 out에 더한다(메시가 풀리지 않으면 더하지 않는다). 오류: lookup 오류,
// OutOfMemory.
Result<void> ResolveEntry(const PlumeMeshResolveInput& input, usize element,
                          PlumeMeshRenderInfo& info, Array<PlumeMeshEntry>& out) noexcept {
    auto picked = ResolvePickMesh(input, element, info);
    if (!picked) {
        return Result<void>::Failure(picked.Error());
    }

    if (picked.Value().IsNull()) {
        return Result<void>::Success();
    }

    const PlumeMeshEntrySettings& source = input.settings->meshes[element];
    PlumeMeshEntry entry(out.GetAllocator());
    if (auto reserved = entry.materials.TryReserve(info.slots.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeMeshSlotMaterial& slot : info.slots) {
        (void)entry.materials.TryPushBack(slot.material);
    }

    if (auto applied = ResolveOverrides(input, info, entry.materials); !applied) {
        return applied;
    }

    ResolveStaticSwitches(*input.settings, entry.materials);

    const MeshLodRange range = ResolveLodRange(source, info);
    if (auto copied = ResolveLodValues(info, range, entry); !copied) {
        return copied;
    }

    entry.sourceIndex = static_cast<int32>(element);
    entry.mesh = picked.Value();
    entry.lodSelection = range.selection;
    entry.firstLod = range.first;
    entry.lodCount = range.count;
    entry.perParticleOpenEnds = range.selection == PlumeMeshLodSelection::PerParticle;
    entry.lodDistanceFactor = source.lodDistanceFactor;
    entry.scale = source.scale;
    entry.rotation = source.rotation;
    entry.pivotOffset = source.pivotOffset;
    entry.pivotOffsetSpace = source.pivotOffsetSpace;
    return out.TryPushBack(Move(entry));
}

} // namespace

Result<void> PlumeResolveMeshEntries(const PlumeMeshResolveInput& input,
                                     Array<PlumeMeshEntry>& out) noexcept {
    out.Clear();
    if (input.settings == nullptr || input.lookup == nullptr) {
        platform::Fatal("Plume mesh entry resolve needs settings and a render info lookup");
    }

    PlumeMeshRenderInfo info(out.GetAllocator());
    for (usize element = 0; element < input.settings->meshes.Size(); ++element) {
        if (auto resolved = ResolveEntry(input, element, info, out); !resolved) {
            out.Clear();
            return resolved;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
