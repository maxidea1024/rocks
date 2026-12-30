// 대상 지형의 머티리얼이 쓰는 칠 layer의 이름(Docs/Design/Terrain 8.10.4절, 8.10.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainMaterialLayers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <World/World.h>

namespace rocks {

namespace {

// 겹치지 않고 null이 아닌 것만 더한다.
Result<void> MaterialLayersAdd(Array<AssetId>& out, const AssetId& material) noexcept {
    return material.IsNull() || out.Contains(material) ? Result<void>::Success()
                                                       : out.TryPushBack(material);
}

// proxy나 component의 머티리얼을 더한다.
Result<void> MaterialLayersAddAll(Array<AssetId>& out, const SoftObjectRef<MaterialBase>& material,
                                  const Array<TerrainPerLodMaterial>& perLod) noexcept {
    Result<void> added = MaterialLayersAdd(out, material.asset);
    for (const TerrainPerLodMaterial& lod : perLod) {
        if (added) {
            added = MaterialLayersAdd(out, lod.material.asset);
        }
    }

    return added;
}

bool MaterialLayersAreSame(const Array<AssetId>& left, const Array<AssetId>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<Span<const Name>> TerrainMaterialLayers::Names() noexcept {
    using Found = Result<Span<const Name>>;
    Array<AssetId> materials(TerrainAllocator());
    if (auto collected = CollectMaterials(materials); !collected) {
        return Found::Failure(collected.Error());
    }

    return Update(Move(materials));
}

Result<Span<const Name>> TerrainMaterialLayers::NamesOf(Span<const AssetId> materials) noexcept {
    Array<AssetId> wanted(TerrainAllocator());
    for (const AssetId& material : materials) {
        if (auto added = MaterialLayersAdd(wanted, material); !added) {
            return Result<Span<const Name>>::Failure(added.Error());
        }
    }

    return Update(Move(wanted));
}

Result<Span<const Name>> TerrainMaterialLayers::Update(Array<AssetId>&& materials) noexcept {
    using Found = Result<Span<const Name>>;
    // 읽지 못한 머티리얼은 다음에 다시 읽는다. 지운 에셋을 되살려도 패키지의 번호는 그대로다.
    if (!isRead_ || !failed_.IsEmpty() || packagesRevision_ != service_.PackagesRevision() ||
        !MaterialLayersAreSame(materials, materials_)) {
        isRead_ = false;
        materials_ = Move(materials);
        if (auto read = Read(); !read) {
            return Found::Failure(read.Error());
        }

        // 처음 여는 패키지도 번호를 올릴 수 있으므로 읽은 뒤의 번호다.
        packagesRevision_ = service_.PackagesRevision();
        isRead_ = true;
    }

    return Found::Success(names_.View());
}

Result<void> TerrainMaterialLayers::Read() noexcept {
    names_.Clear();
    sources_.Clear();
    const Array<AssetId> failedBefore = Move(failed_);
    failed_ = Array<AssetId>(TerrainAllocator());
    NamePool* names = target_.GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 구멍 layer의 이름이 pool에 없으면 그런 이름의 layer도 없다.
    auto hole = names->TryFind(EngineTerrainHoleLayerName);
    Array<Name> found(TerrainAllocator());
    for (const AssetId& material : materials_) {
        if (auto read = service_.CollectMaterialLayers(material, *names, found); !read) {
            if (!failedBefore.Contains(material)) {
                Log::Warning(LogTerrainEditor,
                             "The paint layers of terrain material {Material} could not be read: "
                             "{Error}",
                             material, ErrorCodeName(read.Error()));
            }

            if (auto added = failed_.TryPushBack(material); !added) {
                return added;
            }

            continue;
        }

        for (const Name name : found) {
            const bool isHole = hole && hole.Value() == name;
            if (name.IsNone() || isHole || names_.Contains(name)) {
                continue;
            }

            if (auto reserved = sources_.TryEnsureCapacity(names_.Size() + 1); !reserved) {
                return reserved;
            }

            if (auto added = names_.TryPushBack(name); !added) {
                return added;
            }

            (void)sources_.TryPushBack(material); // 자리를 확보했다
        }
    }

    return Result<void>::Success();
}

AssetId TerrainMaterialLayers::MaterialOf(Name layer) const noexcept {
    for (usize index = 0; index < names_.Size(); ++index) {
        if (names_[index] == layer) {
            return sources_[index];
        }
    }

    return AssetId{};
}

Result<void> TerrainMaterialLayers::CollectMaterials(Array<AssetId>& out) const noexcept {
    const TerrainInfo* info = target_.Info();
    if (info == nullptr) {
        return Result<void>::Success();
    }

    World& world = target_.GetWorld();
    // 부서지는 중인 객체는 건너뛴다. 할당 실패만 오류다.
    Result<void> added = Result<void>::Success();
    const auto addProxy = [&](ObjectHandle proxy) noexcept {
        (void)world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
            if (added) {
                added =
                    MaterialLayersAddAll(out, value.terrainMaterial, value.perLodOverrideMaterials);
            }
        });
    };
    addProxy(info->Owner());
    for (usize index = 0; index < info->RegionCount(); ++index) {
        addProxy(info->RegionAt(index));
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        (void)world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            if (added) {
                added = MaterialLayersAddAll(out, value.overrideMaterial,
                                             value.perLodOverrideMaterials);
            }
        });
    }

    return added;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
