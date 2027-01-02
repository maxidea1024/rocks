#pragma once

#include "IgnisExtractFixture.h"

#include <ContentHashing/PlacementHasher.h>
#include <LevelAssetsEditor/SavedInstanceSource.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <World/EntityRef.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>

// 저장한 자료로 만드는 인스턴스의 시험 지원이다(Docs/Design/Ignis 14.8.11절 — 공개 헤더가 아니다):
// 자료를 손으로 적는 소스와, 그 소스를 쓰는 컴포넌트 하나. 식생 플러그인 없이 추출을 본다.
namespace rocks::ignis_extract_test {

// 시험이 적는 묶음 하나다.
struct TestSavedGroup {
    explicit TestSavedGroup(Allocator& allocator) noexcept
        : group(allocator), ids(allocator), transforms(allocator) {
    }

    // id와 가운데 location, 한 변 size인 육면체를 더한다.
    bool Add(uint32 id, const Vec3d& location, double size) noexcept {
        return ids.TryPushBack(id).IsOk() &&
               transforms
                   .TryPushBack(Transform(Quatd::Identity(), location, Vec3d(size, size, size)))
                   .IsOk();
    }

    SavedInstanceGroup group;
    Array<uint32> ids;
    Array<Transform> transforms;
};

// owner의 묶음을 내는 소스다. 시험이 groups를 고치고 revision을 올린다.
class TestSavedSource final : public SavedInstanceSource {
public:
    explicit TestSavedSource(Allocator& allocator) noexcept
        : groups(allocator), dependencies(allocator) {
    }

    Result<void> ListGroups(const SavedInstanceInput& input,
                            SavedInstanceGroups& out) const noexcept override {
        if (input.component != owner) {
            return Result<void>::Success();
        }

        for (uint32 block = 0; block < groups.Size(); ++block) {
            const SavedInstanceGroup& from = groups[block].group;
            SavedInstanceGroup group(out.groups.GetAllocator());
            group.group = from.group;
            group.part = from.part;
            group.partInstance = from.partInstance;
            group.duplicate = from.duplicate;
            group.block = block;
            group.revision = revision;
            group.count = static_cast<uint32>(groups[block].ids.Size());
            if (from.partInstance == 0) {
                PlacementHasher hasher;
                for (const Transform& placed : groups[block].transforms) {
                    hasher.Add(placed);
                }

                group.placedHash = hasher.Finish();
            }

            group.mesh = from.mesh;
            group.mobility = from.mobility;
            group.castShadow = from.castShadow;
            group.castStaticShadow = from.castStaticShadow;
            group.castShadowAsTwoSided = from.castShadowAsTwoSided;
            group.visibleInReflectionCaptures = from.visibleInReflectionCaptures;
            group.followsDensityScale = from.followsDensityScale;
            group.discardedOnLoad = from.discardedOnLoad;
            if (auto copied = group.overrideMaterials.TryAppend(from.overrideMaterials.View());
                !copied) {
                return copied;
            }

            if (auto pushed = out.groups.TryPushBack(Move(group)); !pushed) {
                return pushed;
            }
        }

        return out.dependencies.TryAppend(dependencies.View());
    }

    Result<void> ReadInstances(const SavedInstanceInput&, const SavedInstanceGroup& group,
                               uint32 first, uint32 count,
                               SavedInstances& out) const noexcept override {
        ++reads;
        if (group.revision != revision) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const TestSavedGroup& from = groups[group.block];
        out.ids.Clear();
        out.transforms.Clear();
        if (auto copied = out.ids.TryAppend(from.ids.View().Slice(first, count)); !copied) {
            return copied;
        }

        // 번호보다 많은 변환은 마지막 구간에 그대로 낸다. 수가 어긋난 자료를 만든다.
        const bool isLast = first + count == from.ids.Size();
        const usize transforms = isLast ? from.transforms.Size() - first : count;
        return out.transforms.TryAppend(from.transforms.View().Slice(first, transforms));
    }

    ObjectHandle owner;
    Array<TestSavedGroup> groups;
    Array<AssetId> dependencies;
    uint64 revision = 1;
    // ReadInstances를 부른 수다.
    mutable uint32 reads = 0;
};

// 소스 하나와 그 컴포넌트다. fixture는 이 객체보다 오래 산다. 부순 뒤에는 fixture로 추출하지
// 않는다.
struct TestSavedInstances {
    explicit TestSavedInstances(Fixture& target) noexcept
        : fixture(target), registry(target.env.allocator), source(target.env.allocator) {
        fixture.savedInstances = &registry;
        ready = registry.Add(ObjectTypeIdOf<SphereComponent>(), source).IsOk();
    }

    ~TestSavedInstances() noexcept {
        fixture.savedInstances = nullptr;
    }

    TestSavedInstances(const TestSavedInstances&) = delete;
    TestSavedInstances& operator=(const TestSavedInstances&) = delete;

    // 컴포넌트를 level의 location에 둔다. 저장하지 않는 Actor면 transient다.
    bool Spawn(ObjectHandle level, const Vec3d& location = Vec3d(),
               bool transient = false) noexcept {
        World& world = fixture.GetWorld();
        SpawnParams params;
        params.level = level;
        params.transient = transient;
        // 저장하지 않는 Actor에는 Guid를 정해 줄 수 없다.
        params.entityGuid = transient ? Guid{} : Guid{0x5341564544000000ull, 1};
        auto spawned = world.SpawnActor<Actor>(params);
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto component = world.AddComponent<SphereComponent>(actor);
        if (!component) {
            return false;
        }

        source.owner = component.Value();
        return fixture.Edit<SphereComponent>(source.owner, [&](SphereComponent& value) noexcept {
            return value.SetRelativeTransform(Transform(Quatd::Identity(), location, Vec3d::One()));
        });
    }

    // type·part의 묶음을 더한다. 메시는 Cornell 육면체다. 돌려준 참조는 다음 AddGroup까지다.
    TestSavedGroup* AddGroup(AssetId type, AssetId material, uint32 part = 0) noexcept {
        TestSavedGroup group(fixture.env.allocator);
        group.group.group = type;
        group.group.part = part;
        group.group.mesh = fixture.mesh;
        for (const TestSavedGroup& other : source.groups) {
            group.group.duplicate +=
                other.group.group == type && other.group.part == part ? 1u : 0u;
        }

        if (!group.group.overrideMaterials.TryPushBack(material) ||
            !source.groups.TryPushBack(Move(group))) {
            return nullptr;
        }

        return &source.groups[source.groups.Size() - 1];
    }

    // 묶음의 굽기 키다.
    LightBakeKey KeyOf(AssetId type, uint32 part = 0, uint32 duplicate = 0) noexcept {
        auto entity = fixture.GetWorld().MakeEntityRef(fixture.env.allocator, source.owner);
        if (!entity) {
            return {};
        }

        return MakeLightBakeKey(entity.Value().entity, entity.Value().subPath.View(),
                                LightBakeInstanceGroup{type.value, part, 0, duplicate});
    }

    Fixture& fixture;
    SavedInstanceSourceRegistry registry;
    TestSavedSource source;
    ObjectHandle actor;
    bool ready = false;
};

} // namespace rocks::ignis_extract_test
