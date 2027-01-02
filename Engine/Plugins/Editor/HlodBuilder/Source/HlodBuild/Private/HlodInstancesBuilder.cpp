#include <HlodBuild/HlodInstancesBuilder.h>

#include "HlodBuildLog.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Hlod/HlodInstancesSettings.generated.h>
#include <Hlod/HlodInstancesSettings.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <LevelMeshBatching/MeshBatchGroups.h>
#include <Mesh/StaticMesh/StaticMesh.h>

namespace rocks {

namespace {

// 기준 화면(가로 1920, 세로 1080, 가로 시야각 90도)에서 지름을 화면 크기로 바꾸는 값이다(4.5절).
// UE ComputeBoundsScreenSize처럼 가로와 세로 배율 가운데 큰 쪽(세로 16/9)을 쓴다.
constexpr double ReferenceScreenScale = 1920.0 / 1080.0;

// 인스턴스의 월드 상자를 filter가 재는 값으로 바꾼다.
double MeasureInstance(const Vec3d& extent, HlodInstanceFilter filter) noexcept {
    const Vec3d size = extent * 2.0;
    switch (filter) {
    case HlodInstanceFilter::None:
        break;
    case HlodInstanceFilter::MinExtent:
        return extent.Length();
    case HlodInstanceFilter::MinArea:
        return 2.0 * (size.x * size.y + size.y * size.z + size.z * size.x);
    case HlodInstanceFilter::MinVolume:
        return size.x * size.y * size.z;
    }

    return 0.0;
}

Result<void> AddGuid(Array<uint8>& out, const Guid& value) noexcept {
    const auto bytes = GuidBytes(value);
    return out.TryAppend(bytes.View());
}

class InstancesBuild {
public:
    InstancesBuild(Allocator& allocator, const HlodBuildInput& input,
                   const HlodInstancesSettings& settings, HlodBuildOutput& out) noexcept
        : allocator_(allocator), input_(input), settings_(settings), out_(out), meshes_(allocator) {
    }

    Result<void> Run() noexcept {
        for (const HlodSource& source : input_.sources) {
            const HlodMeshFacts* facts = FindHlodMesh(input_, source.mesh);
            if (facts == nullptr) {
                Log::Error(LogHlodBuild,
                           "The HLOD instances builder got no facts of mesh {Mesh} used by "
                           "component {Component}",
                           source.mesh.value, source.component.View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto added = source.canInstance ? Gather(source, *facts) : Copy(source, *facts);
            if (!added) {
                return added;
            }
        }

        mesh_batch::MeshBatchSet grouped(allocator_);
        if (auto made = mesh_batch::GroupMeshes(allocator_, meshes_, grouped); !made) {
            return made;
        }

        for (mesh_batch::MeshBatch& batch : grouped.batches) {
            if (auto added = AddBatch(batch); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    // 인스턴스의 월드 상자다. 하나뿐인 소스는 정점을 옮기는 변형까지 담은 소스의 상자를 쓴다.
    static Vec3d InstanceExtent(const HlodSource& source, const HlodMeshFacts& facts,
                                const Mat4d& world) noexcept {
        return source.instances.Size() == 1
                   ? (source.bounds.max - source.bounds.min) * 0.5
                   : TransformBoxSphereBounds(facts.bounds, world).boxExtent;
    }

    bool Keeps(const HlodSource& source, const HlodMeshFacts& facts, const Mat4d& world) noexcept {
        if (settings_.filter == HlodInstanceFilter::None ||
            MeasureInstance(InstanceExtent(source, facts, world), settings_.filter) >=
                static_cast<double>(settings_.filterValue)) {
            return true;
        }

        ++out_.filteredInstances;
        return false;
    }

    static Span<const float> CustomData(const HlodSource& source, usize instance) noexcept {
        const auto floats = static_cast<usize>(source.customFloats);
        return source.customData.View().Slice(instance * floats, floats);
    }

    // 함께 묶을 소스를 모은다. 묶는 기준은 설정에 batching, 메시, 고른 머티리얼을 이은 것이다.
    Result<void> Gather(const HlodSource& source, const HlodMeshFacts& facts) noexcept {
        mesh_batch::SourceMesh mesh(allocator_);
        mesh.actor = source.actor;
        mesh.standsAlone = source.standsAlone;
        mesh.customFloats = source.customFloats;
        for (usize index = 0; index < source.instances.Size(); ++index) {
            const Mat4d& world = source.instances[index];
            if (!Keeps(source, facts, world)) {
                continue;
            }

            const auto transform = Transform::TryFromMatrix(world);
            if (!transform) {
                return Result<void>::Failure(transform.Error());
            }

            if (auto added = mesh.transforms.TryPushBack(transform.Value()); !added) {
                return added;
            }

            if (auto added = mesh.customData.TryAppend(CustomData(source, index)); !added) {
                return added;
            }
        }

        if (mesh.transforms.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto named = mesh.name.TryAssign(source.component.View()); !named) {
            return named;
        }

        if (auto made = MakeGroupRecord(source, mesh.record); !made) {
            return made;
        }

        return meshes_.TryPushBack(Move(mesh));
    }

    static Result<void> MakeGroupRecord(const HlodSource& source, Array<uint8>& out) noexcept {
        if (auto added = out.TryPushBack(static_cast<uint8>(source.batching)); !added) {
            return added;
        }

        if (auto added = AddGuid(out, source.mesh.value); !added) {
            return added;
        }

        // 슬롯 수는 메시마다 정해져 있어 따로 적지 않아도 설정과 경계가 섞이지 않는다.
        for (const AssetId& material : source.materials) {
            if (auto added = AddGuid(out, material.value); !added) {
                return added;
            }
        }

        return out.TryAppend(source.settings.View());
    }

    // 묶을 수 없는 소스다. 인스턴스마다 같은 종류의 Component 하나로 옮긴다. shear는 Component의
    // 자리로만 나타낼 수 있기 때문이다.
    Result<void> Copy(const HlodSource& source, const HlodMeshFacts& facts) noexcept {
        for (usize index = 0; index < source.instances.Size(); ++index) {
            const Mat4d& world = source.instances[index];
            if (!Keeps(source, facts, world)) {
                continue;
            }

            HlodOutputComponent component(allocator_);
            component.shape = HlodOutputShape::Copy;
            component.type = source.type;
            component.customFloats = source.customFloats;
            component.randomSeed = source.randomSeed;
            if (auto added = component.instances.TryPushBack(world); !added) {
                return added;
            }

            if (auto added = component.customData.TryAppend(CustomData(source, index)); !added) {
                return added;
            }

            if (auto added = Add(source, facts, component); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddBatch(mesh_batch::MeshBatch& batch) noexcept {
        const HlodSource* source = FindSource(batch.firstActor, batch.firstName.View());
        const HlodMeshFacts* facts =
            source != nullptr ? FindHlodMesh(input_, source->mesh) : nullptr;
        if (facts == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        HlodOutputComponent component(allocator_);
        // 인스턴스 Component는 인스턴스가 하나여도 바꾸지 않는다. 정적 메시에는 인스턴스별 값과
        // 씨앗을 둘 곳이 없다.
        const bool single = batch.sources == 1 && !source->instanced;
        component.shape = single ? HlodOutputShape::StaticMesh : HlodOutputShape::Instances;
        component.customFloats = batch.customFloats;
        component.customData = Move(batch.customData);
        if (!single) {
            // 씨앗이 0이면 실행할 때마다 달라진다. 여럿을 합친 것은 묶음의 번호에서 정한다.
            component.randomSeed =
                batch.sources == 1
                    ? source->randomSeed
                    : static_cast<int32>(static_cast<uint32>(batch.node.low) >> 1) | 1;
        }

        if (!component.instances.TryReserve(batch.transforms.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const Transform& transform : batch.transforms) {
            if (auto added = component.instances.TryPushBack(transform.ToMatrix()); !added) {
                return added;
            }
        }

        return Add(*source, *facts, component);
    }

    // 소스에서 그대로 오는 값을 채워 결과에 더한다.
    Result<void> Add(const HlodSource& source, const HlodMeshFacts& facts,
                     HlodOutputComponent& component) noexcept {
        component.batching = source.batching;
        component.mesh = source.mesh;
        if (auto copied = component.materials.TryAppend(source.materials.View()); !copied) {
            return copied;
        }

        if (auto copied = component.settings.TryAppend(source.settings.View()); !copied) {
            return copied;
        }

        component.disallowPolyte = !settings_.allowPolyte;
        // Polyte 메시는 거리에 맞는 클러스터를 스스로 고른다.
        if (!facts.hasPolyte || component.disallowPolyte) {
            component.forcedLodModel = ChooseLod(source, facts, component.instances.View());
        }

        return out_.components.TryPushBack(Move(component));
    }

    // SetForcedLodModel의 값이다. 묶음은 LOD 하나로 그리므로 가장 큰 인스턴스에 맞춘다.
    int32 ChooseLod(const HlodSource& source, const HlodMeshFacts& facts,
                    Span<const Mat4d> instances) const noexcept {
        // 그릴 때 메시의 LOD 수로 잘린다.
        constexpr auto LastLodModel = static_cast<int32>(StaticMeshMaxLods);
        if (settings_.lod == HlodInstanceLod::Lowest) {
            return LastLodModel;
        }

        double radius = 0.0;
        for (const Mat4d& world : instances) {
            radius =
                math::Max(radius, source.instances.Size() == 1
                                      ? InstanceExtent(source, facts, world).Length()
                                      : TransformBoxSphereBounds(facts.bounds, world).sphereRadius);
        }

        const double size = ReferenceScreenScale * radius / math::Max(input_.visibleDistance, 1.0);
        for (usize lod = facts.lodScreenSizes.Size(); lod > 1; --lod) {
            if (static_cast<double>(facts.lodScreenSizes[lod - 1]) > size) {
                return static_cast<int32>(lod);
            }
        }

        return 1;
    }

    // 소스는 Actor, Component 경로 순이다.
    const HlodSource* FindSource(const Guid& actor, StringView component) const noexcept {
        usize first = 0;
        usize count = input_.sources.Size();
        while (count > 0) {
            const usize half = count / 2;
            const HlodSource& middle = input_.sources[first + half];
            const bool before =
                middle.actor == actor
                    ? StringView::CompareBytes(middle.component.View(), component) < 0
                    : GuidLess(middle.actor, actor);
            if (before) {
                first += half + 1;
                count -= half + 1;
            } else {
                count = half;
            }
        }

        return first < input_.sources.Size() && input_.sources[first].actor == actor &&
                       input_.sources[first].component.View() == component
                   ? &input_.sources[first]
                   : nullptr;
    }

    Allocator& allocator_;
    const HlodBuildInput& input_;
    const HlodInstancesSettings& settings_;
    HlodBuildOutput& out_;
    Array<mesh_batch::SourceMesh> meshes_;
};

} // namespace

Result<void> HlodInstancesBuilder::ReadSettings(const HlodLayerAsset& layer, TypeRegistry& types,
                                                Allocator& allocator,
                                                InstancedStruct<>& out) const noexcept {
    if (auto made = out.Emplace<HlodInstancesSettings>(types, allocator); !made) {
        return made;
    }

    *out.Get<HlodInstancesSettings>() = layer.instances;
    return Result<void>::Success();
}

bool HlodInstancesBuilder::UsesLodScreenSizes(const InstancedStruct<>& settings) const noexcept {
    const HlodInstancesSettings* instances = settings.Get<HlodInstancesSettings>();
    return instances != nullptr && instances->lod == HlodInstanceLod::ByDistance;
}

Result<void> HlodInstancesBuilder::Build(Allocator& allocator, const HlodBuildInput& input,
                                         HlodBuildOutput& out) const noexcept {
    const HlodInstancesSettings* settings =
        input.settings != nullptr ? input.settings->Get<HlodInstancesSettings>() : nullptr;
    if (settings == nullptr) {
        Log::Error(LogHlodBuild, "The HLOD instances builder got no instances settings");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return InstancesBuild(allocator, input, *settings, out).Run();
}

} // namespace rocks
