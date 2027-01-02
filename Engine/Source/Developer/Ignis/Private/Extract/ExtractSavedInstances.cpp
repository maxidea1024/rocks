#include "Cache/NoteRead.h"
#include "ExtractGameLane.h"
#include "ExtractMeshUse.h"
#include "ExtractParallel.h"
#include "ExtractSavedInstances.h"
#include "InstanceMatrix.h"
#include "IsComponent.h"

#include <Core/Math/MathUtility.h>
#include <LevelAssetsEditor/SavedInstanceSource.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::bake_extract {

namespace ExtractSavedInstances_cpp {

namespace {

// 게임 스레드의 일 하나가 읽는 인스턴스 수다.
constexpr uint32 ChunkInstances = 4096;
// 변환을 행렬로 바꾸기 전에 함께 두는 인스턴스와 구간의 수다.
constexpr usize BatchInstances = 64 * ChunkInstances;
constexpr usize BatchChunks = 4096;

// 묶음 하나의 구간이다.
struct Chunk {
    // ExtractState::savedGroups 번호다.
    uint32 record = 0;
    uint32 first = 0;
    uint32 count = 0;
};

bool IsStatic(const SavedInstanceGroup& group) noexcept {
    return group.mobility == ComponentMobility::Static;
}

// 구운 빛을 가리는 묶음인지다. 게임에서 줄거나 사라질 수 있는 것은 나무 없는 그늘이 남으므로
// 아니다.
bool OccludesBake(const SavedInstanceGroup& group) noexcept {
    return IsStatic(group) && group.castShadow && group.castStaticShadow &&
           !group.followsDensityScale && !group.discardedOnLoad;
}

// groups[number]와 정체가 같은 앞 묶음의 수다.
uint32 DuplicateNumber(const Array<SavedInstanceGroup>& groups, usize number) noexcept {
    const SavedInstanceGroup& group = groups[number];
    uint32 count = 0;
    for (usize index = 0; index < number; ++index) {
        const SavedInstanceGroup& other = groups[index];
        count += other.group == group.group && other.part == group.part &&
                         other.partInstance == group.partInstance
                     ? 1u
                     : 0u;
    }

    return count;
}

// 묶음의 깃발에서 정해지는 컴포넌트 값이다.
void ApplyGroup(const SavedInstanceGroup& group, MeshComponent& component) noexcept {
    component.instanced = true;
    component.isSaved = true;
    component.visibleInSkyCapture = group.visibleInReflectionCaptures;
    component.skyOnly = !OccludesBake(group);
    // 하늘 전용의 그림자는 실시간 그림자다.
    if (group.castShadow) {
        component.flags |= BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    }

    if (group.castShadowAsTwoSided) {
        component.flags |= BakeInstanceFlagBit(BakeInstanceFlags::CastShadowAsTwoSided);
    }
}

// 묶음을 얻으려고 본 에셋을 적는다. 여러 컴포넌트가 같은 에셋을 보므로 한 번씩만 적는다.
Result<void> NoteDependencies(ExtractState& state, const ExtractGame& game,
                              const Array<AssetId>& dependencies) noexcept {
    const usize known = state.savedGroupAssets.Size();
    for (const AssetId& asset : dependencies) {
        if (auto noted = NoteRead(state, game, asset, state.savedGroupAssets); !noted) {
            return noted;
        }
    }

    return NoteKept(
        state, state.savedGroupAssets.View().Slice(known, state.savedGroupAssets.Size() - known));
}

// 쓰지 않을 묶음을 빼고, 남은 묶음의 자리를 잡고 구간으로 나눈다.
Result<void> PlanChunks(ExtractState& state, Array<Chunk>& chunks) noexcept {
    for (uint32 number = 0; number < state.savedGroups.Size(); ++number) {
        SavedGroupRecord& record = state.savedGroups[number];
        if (record.component.skyOnly && !state.CapturesUnbaked(IsStatic(record.group))) {
            continue;
        }

        const uint32 count = record.group.count;
        if (!record.component.instanceWorlds.TryResize(count) ||
            !record.component.instanceIds.TryResize(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 first = 0; first < count;) {
            const Chunk chunk{number, first, math::Min(count - first, ChunkInstances)};
            if (auto pushed = chunks.TryPushBack(chunk); !pushed) {
                return pushed;
            }

            first += chunk.count;
        }
    }

    return Result<void>::Success();
}

// chunks[begin]부터 함께 읽을 구간의 끝이다.
usize BatchEnd(const Array<Chunk>& chunks, usize begin) noexcept {
    usize end = begin;
    usize instances = 0;
    while (end < chunks.Size() && end - begin < BatchChunks && instances < BatchInstances) {
        instances += chunks[end].count;
        ++end;
    }

    return end;
}

Result<void> ReadChunk(const ExtractState& state, ExtractGame& game, const Chunk& chunk,
                       SavedInstances& out) noexcept {
    const SavedGroupRecord& record = state.savedGroups[chunk.record];
    const ObjectHandle component = record.component.component;
    // 목록을 적은 뒤로 지웠다. 이것만 빼면 어느 때의 장면도 아니다.
    if (game.world.IsPendingDestroy(component)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = record.source->ReadInstances({&game.world, component, &game.packages}, record.group,
                                             chunk.first, chunk.count, out);
    return read ? Result<void>::Success() : Result<void>::Failure(ListedObjectError(read.Error()));
}

// 읽은 구간을 world 행렬로 바꿔 자기 자리에 넣는다. 구간마다 쓰는 자리가 다르다.
ErrorCode StoreChunk(ExtractState& state, const Chunk& chunk, const SavedInstances& read) noexcept {
    if (read.ids.Size() != chunk.count || read.transforms.Size() != chunk.count) {
        return ErrorCode::CorruptData;
    }

    MeshComponent& component = state.savedGroups[chunk.record].component;
    for (uint32 index = 0; index < chunk.count; ++index) {
        if (index > 0 && read.ids[index - 1] >= read.ids[index]) {
            return ErrorCode::CorruptData;
        }

        component.instanceIds[chunk.first + index] = read.ids[index];
        component.instanceWorlds[chunk.first + index] =
            InstanceMatrix(read.transforms[index], component.world);
    }

    return ErrorCode::None;
}

Result<void> ReadChunks(ExtractState& state, const Array<Chunk>& chunks) noexcept {
    Array<SavedInstances> read(state.allocator);
    for (usize begin = 0; begin < chunks.Size();) {
        const usize count = BatchEnd(chunks, begin) - begin;
        while (read.Size() < count) {
            if (auto added = read.TryEmplaceBack(state.allocator); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (auto ran = state.lane.RunEach(ExtractJobKind::ReadSavedInstances, count,
                                          [&](ExtractGame& game, usize index) noexcept {
                                              return ReadChunk(state, game, chunks[begin + index],
                                                               read[index]);
                                          });
            !ran) {
            return ran;
        }

        if (auto stored = RunExtractTasks(state, count,
                                          [&](usize index) noexcept {
                                              return StoreChunk(state, chunks[begin + index],
                                                                read[index]);
                                          });
            !stored) {
            return stored;
        }

        begin += count;
    }

    // 구간 사이에서도 번호가 커져야 한다.
    for (const Chunk& chunk : chunks) {
        const Array<uint32>& ids = state.savedGroups[chunk.record].component.instanceIds;
        if (chunk.first > 0 && ids[chunk.first - 1] >= ids[chunk.first]) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace ExtractSavedInstances_cpp

Result<const SavedInstanceSource*> FindSavedInstanceSource(const ExtractState& state, World& world,
                                                           ObjectHandle component) noexcept {
    using Out = Result<const SavedInstanceSource*>;
    if (state.savedInstances == nullptr || state.savedInstances->Count() == 0) {
        return Out::Success(nullptr);
    }

    ObjectRegistry& objects = world.Objects();
    auto type = objects.AcquireType(world.Access(), component);
    if (!type) {
        return Out::Failure(type.Error());
    }

    return state.savedInstances->Find(objects.Types(), type.Value().Schema().id);
}

Result<void> ListSavedGroups(ExtractState& state, ExtractGame& game,
                             const SavedInstanceSource& source,
                             const MeshPlacement& placement) noexcept {
    using namespace ExtractSavedInstances_cpp;
    World& world = game.world;
    const ObjectHandle component = placement.component;
    if (!IsA<SceneComponent>(world, component)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool isVisible = false;
    Mat4d componentWorld;
    if (auto read = world.With<SceneComponent>(component,
                                               [&](SceneComponent& value) noexcept {
                                                   isVisible = value.GetVisibleFlag();
                                                   componentWorld = value.WorldMatrix();
                                               });
        !read) {
        return read;
    }

    if (!isVisible) {
        return Result<void>::Success();
    }

    SavedInstanceGroups listed(state.allocator);
    if (auto done = source.ListGroups({&world, component, &game.packages}, listed); !done) {
        return done;
    }

    if (auto noted = NoteDependencies(state, game, listed.dependencies); !noted) {
        return noted;
    }

    auto entity = world.MakeEntityRef(state.allocator, component);
    if (!entity) {
        return Result<void>::Failure(entity.Error());
    }

    for (usize number = 0; number < listed.groups.Size(); ++number) {
        SavedInstanceGroup& group = listed.groups[number];
        if (group.count == 0 || group.mesh.IsNull() ||
            (!OccludesBake(group) && !group.visibleInReflectionCaptures)) {
            continue;
        }

        const LightBakeInstanceGroup identity{group.group.value, group.part, group.partInstance,
                                              DuplicateNumber(listed.groups, number)};
        SavedGroupRecord record(state.allocator);
        record.source = &source;
        static_cast<MeshPlacement&>(record.component) = placement;
        record.component.key =
            MakeLightBakeKey(entity.Value().entity, entity.Value().subPath.View(), identity);
        record.component.world = componentWorld;
        ApplyGroup(group, record.component);
        record.component.overrides = Move(group.overrideMaterials);
        // 숫자와 id는 옮겨도 listed에 남는다. 뒤의 묶음이 겹침 번호를 셀 때 본다.
        record.group = Move(group);

        if (auto pushed = state.savedGroups.TryPushBack(Move(record)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadSavedGroups(ExtractState& state) noexcept {
    using namespace ExtractSavedInstances_cpp;
    Array<Chunk> chunks(state.allocator);
    if (auto planned = PlanChunks(state, chunks); !planned) {
        return planned;
    }

    if (auto read = ReadChunks(state, chunks); !read) {
        return read;
    }

    for (SavedGroupRecord& record : state.savedGroups) {
        MeshComponent& component = record.component;
        // 읽지 않기로 한 묶음이다.
        if (component.instanceWorlds.IsEmpty()) {
            continue;
        }

        const AssetId mesh = record.group.mesh;
        auto added = component.skyOnly ? state.skyMeshes.TryPushBack(SkyMeshCandidate{
                                             mesh, Move(component), IsStatic(record.group)})
                                       : AddMeshComponent(state, mesh, Move(component));
        if (!added) {
            return added;
        }
    }

    state.savedGroups.Clear();
    return Result<void>::Success();
}

} // namespace rocks::bake_extract
