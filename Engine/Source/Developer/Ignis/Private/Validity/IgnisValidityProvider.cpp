#include "../Extract/LightValues.h"
#include "../Fingerprint/BakeFingerprints.h"
#include "../Fingerprint/InstanceValues.h"
#include "../IgnisAllocator.h"
#include "../OpenPackages.h"
#include "../ReadMeshShape.h"
#include "AssetContentStamp.h"
#include "PassingFailure.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeOccluder.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 구운 조명의 유효성 판정이다(Docs/Design/Ignis 14.9.10절 "provider").
namespace rocks {

namespace ignis_validity_provider {

namespace {

constexpr LogCategory LogIgnisValidity{"Ignis"};

} // namespace

} // namespace ignis_validity_provider

// 읽은 에셋과 그때의 판이다.
struct IgnisValidityProvider::StampedAsset {
    AssetId asset;
    bake_validity::AssetContentStamp stamp;
};

struct IgnisValidityProvider::AssetState {
    explicit AssetState(Allocator& allocator) noexcept : parts(allocator) {
    }

    AssetId id;
    AssetKind kind = AssetKind::Mesh;
    usize index = 0;
    // 읽을 일로 적혀 있다.
    bool queued = false;
    // 한 번은 읽어 보았다. 아니면 모르는 에셋이다.
    bool known = false;
    // 마지막 읽기의 오류다(None이면 값이 있다).
    ErrorCode error = ErrorCode::None;
    // 0이 아니면 이 번째 Update부터 다시 읽는다(잠깐 읽을 수 없었다).
    uint64 retryAt = 0;
    // 잠깐 읽을 수 없음을 이미 알렸다.
    bool postponeWarned = false;
    // 마지막으로 읽은 내용의 판이다.
    bake_validity::AssetContentStamp stamp;
    // 메시가 기댄 부품과 높이 텍스처, 찾지 못한 참조의 판이다.
    Array<StampedAsset> parts;
    // 조립 메시라 라이트맵을 받지 않는다.
    bool isAssembly = false;
    ContentHash shapeKey{};
    // 제약을 적용한 메시 라이트맵 해상도다.
    int32 lightmapResolution = 0;
    UniquePtr<LightingValidityTable> table;
};

IgnisValidityProvider::IgnisValidityProvider(EditorPackageSet& packages,
                                             HostProfile hostProfile) noexcept
    : packages_(packages), hostProfile_(Move(hostProfile)), assets_(detail::IgnisAllocator()),
      indices_(detail::IgnisAllocator()), queue_(detail::IgnisAllocator()) {
}

IgnisValidityProvider::~IgnisValidityProvider() = default;

bool IgnisValidityProvider::IsPassingFailure(ErrorCode error) noexcept {
    return bake_validity::IsPassingFailure(error);
}

void IgnisValidityProvider::Update(uint32 reads, uint32 checks) noexcept {
    ++updateCount_;
    const usize count = assets_.Size();
    usize checked = 0;
    for (usize visited = 0; visited < count && checked < checks; ++visited) {
        cursor_ = cursor_ < count ? cursor_ : 0;
        AssetState& state = *assets_[cursor_];
        ++cursor_;
        ++checked;
        if (state.queued || updateCount_ < state.retryAt) {
            continue;
        }

        checked += state.parts.Size();
        if (!state.known || state.retryAt != 0 || IsStale(state)) {
            Enqueue(state);
        }
    }

    for (uint32 read = 0; read < reads && queueHead_ < queue_.Size(); ++read) {
        AssetState& state = *assets_[queue_[queueHead_]];
        ++queueHead_;
        state.queued = false;
        changed_ = Read(state) || changed_;
    }

    if (queueHead_ < queue_.Size()) {
        return;
    }

    // 에셋마다 올리면 Level을 여는 동안 프레임마다 모든 proxy를 다시 묻는다.
    queue_.Clear();
    queueHead_ = 0;
    if (changed_) {
        changed_ = false;
        ++revision_;
    }
}

usize IgnisValidityProvider::PendingCount() const noexcept {
    return queue_.Size() - queueHead_;
}

Optional<int32> IgnisValidityProvider::FindLightmapResolution(AssetId mesh) noexcept {
    const AssetState* state = Ask(mesh, AssetKind::Mesh);
    if (state == nullptr || !state->known || state->error != ErrorCode::None || state->isAssembly) {
        return {};
    }

    return state->lightmapResolution;
}

uint32 IgnisValidityProvider::FingerprintVersion() const noexcept {
    return bake_extract::BakeFingerprintVersion;
}

const LightingValidityTable* IgnisValidityProvider::FindTable(AssetId lightingData) noexcept {
    const AssetState* state = Ask(lightingData, AssetKind::LightingData);
    return state != nullptr ? state->table.Get() : nullptr;
}

bool IgnisValidityProvider::IsInstanceValid(World& world, ObjectHandle component,
                                            const LightmapInstanceEntry& entry) noexcept {
    // 지문이 없는 항목(정적 메시가 아닌 컴포넌트)은 견줄 수 없다.
    if (entry.inputFingerprint == 0) {
        return true;
    }

    bake_extract::InstanceValues values;
    if (!bake_extract::ReadInstanceValues(world, component, values)) {
        return true;
    }

    if (values.mesh.IsNull()) {
        return false;
    }

    const AssetState* state = Ask(values.mesh, AssetKind::Mesh);
    if (state == nullptr || !state->known) {
        return true;
    }

    if (state->error != ErrorCode::None) {
        return false;
    }

    if (values.isInstanced) {
        auto fingerprint =
            bake_extract::InstancesFingerprint({values.world, state->shapeKey, values.placedHash});
        return !fingerprint || fingerprint.Value() == entry.inputFingerprint;
    }

    auto shapeKey = bake_extract::BentMeshShapeKey(state->shapeKey, values.bend);
    if (!shapeKey) {
        return true;
    }

    const bake_extract::InstanceFingerprintInput input{
        entry.lod, values.world, values.overridesResolution, values.overriddenResolution,
        shapeKey.Value()};
    auto fingerprint = bake_extract::InstanceFingerprint(input);
    return !fingerprint || fingerprint.Value() == entry.inputFingerprint;
}

bool IgnisValidityProvider::AreInstancesValid(World& world, const LightBakeInstanceQuery& query,
                                              const LightmapInstanceEntry& entry) noexcept {
    if (entry.inputFingerprint == 0) {
        return true;
    }

    if (query.mesh.IsNull()) {
        return false;
    }

    const AssetState* state = Ask(query.mesh, AssetKind::Mesh);
    if (state == nullptr || !state->known) {
        return true;
    }

    if (state->error != ErrorCode::None) {
        return false;
    }

    auto matrix = world.With<SceneComponent>(
        query.component, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    if (!matrix) {
        return true;
    }

    auto fingerprint =
        bake_extract::InstancesFingerprint({matrix.Value(), state->shapeKey, query.placedHash});
    return !fingerprint || fingerprint.Value() == entry.inputFingerprint;
}

bool IgnisValidityProvider::IsLightValid(World& world, ObjectHandle light,
                                         const LightBakeLightEntry& entry) noexcept {
    bake_extract::LightValues values;
    if (!bake_extract::ReadLightValues(world, light, values)) {
        return true;
    }

    auto fingerprint = bake_extract::LightFingerprint(values);
    return !fingerprint || fingerprint.Value() == entry.inputFingerprint;
}

IgnisValidityProvider::AssetState* IgnisValidityProvider::Ask(AssetId id, AssetKind kind) noexcept {
    if (const usize* found = indices_.Find(id.value)) {
        AssetState& state = *assets_[*found];
        return state.kind == kind ? &state : nullptr;
    }

    auto made = UniquePtr<AssetState>::TryMake(detail::IgnisAllocator(), detail::IgnisAllocator());
    if (!made) {
        return nullptr;
    }

    const usize index = assets_.Size();
    AssetState& state = *made.Value();
    state.id = id;
    state.kind = kind;
    state.index = index;
    if (!indices_.Insert(id.value, index)) {
        return nullptr;
    }

    if (!assets_.TryPushBack(Move(made.Value()))) {
        (void)indices_.Erase(id.value);
        return nullptr;
    }

    Enqueue(state);
    return &state;
}

bool IgnisValidityProvider::IsStale(const AssetState& state) const noexcept {
    if (!(bake_validity::ReadAssetContentStamp(packages_, state.id) == state.stamp)) {
        return true;
    }

    for (const StampedAsset& part : state.parts) {
        if (!(bake_validity::ReadAssetContentStamp(packages_, part.asset) == part.stamp)) {
            return true;
        }
    }

    return false;
}

void IgnisValidityProvider::Enqueue(AssetState& state) noexcept {
    // 적지 못하면 다음에 돌아볼 때 다시 적는다(모르거나 표식이 다르다).
    state.queued = queue_.TryPushBack(state.index).IsOk();
}

void IgnisValidityProvider::Postpone(AssetState& state, ErrorCode error) noexcept {
    using namespace ignis_validity_provider;
    state.retryAt = updateCount_ + RetryUpdates;
    if (state.postponeWarned) {
        return;
    }

    state.postponeWarned = true;
    Log::Warning(LogIgnisValidity,
                 "Asset {Asset} cannot be read right now for the lighting validity check: {Error}; "
                 "its last known state is used until it can be read",
                 state.id.value, ErrorCodeName(error));
}

bool IgnisValidityProvider::Read(AssetState& state) noexcept {
    using namespace ignis_validity_provider;
    ++readCount_;
    const bool known = state.known;
    const ErrorCode oldError = state.error;
    const ContentHash oldKey = state.shapeKey;
    const int32 oldResolution = state.lightmapResolution;
    const bool wasAssembly = state.isAssembly;
    const bool hadTable = state.table.Get() != nullptr;
    // 읽기 전의 판이다. 읽는 사이에 바뀌었으면 다음에 다시 읽는다.
    const bake_validity::AssetContentStamp stamp =
        bake_validity::ReadAssetContentStamp(packages_, state.id);
    Array<StampedAsset> parts(detail::IgnisAllocator());
    auto read = ReadValue(state, parts);
    if (!read && IsPassingFailure(read.Error())) {
        // ReadValue는 실패하면 값을 바꾸지 않는다.
        Postpone(state, read.Error());
        return false;
    }

    state.stamp = stamp;
    state.parts = Move(parts);
    state.retryAt = 0;
    state.postponeWarned = false;
    state.known = true;
    state.error = read ? ErrorCode::None : read.Error();
    if (state.kind == AssetKind::LightingData) {
        if (!read) {
            state.table.Reset();
            if (oldError == ErrorCode::None) {
                Log::Warning(LogIgnisValidity,
                             "Lighting data {Asset} could not be read for the lighting validity "
                             "check: {Error}; it is drawn without the check",
                             state.id.value, ErrorCodeName(state.error));
            }
        }

        return hadTable || state.table.Get() != nullptr;
    }

    if (!read && oldError == ErrorCode::None) {
        Log::Warning(LogIgnisValidity,
                     "Mesh {Asset} could not be read for the lighting validity check: {Error}; its "
                     "instances are drawn unbuilt",
                     state.id.value, ErrorCodeName(state.error));
    }

    const bool wasFailed = oldError != ErrorCode::None;
    const bool isDifferent = !(oldKey == state.shapeKey) || wasAssembly != state.isAssembly ||
                             oldResolution != state.lightmapResolution;
    return !known || wasFailed != !read || (read && isDifferent);
}

Result<void> IgnisValidityProvider::ReadValue(AssetState& state,
                                              Array<StampedAsset>& parts) noexcept {
    return detail::ReadPackage(packages_, state.id, [&](ObjectHandle package) noexcept {
        return ReadPackage(state, package, parts);
    });
}

Result<void> IgnisValidityProvider::ReadMesh(AssetState& state, ObjectHandle mesh,
                                             Array<StampedAsset>& parts) noexcept {
    bool isAssembly = false;
    bool hasDisplacementMaps = false;
    {
        auto borrowed = packages_.Registry().Resolve<StaticMesh>(packages_.Access(), mesh);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        isAssembly = !value.Value()->assembly.IsEmpty();
        hasDisplacementMaps = detail::HasDisplacementMaps(*value.Value());
    }

    // 부품이나 높이 텍스처의 패키지를 열 수 있으므로 메시를 놓고 부른다.
    return isAssembly ? ReadAssembly(state, mesh, parts)
                      : ReadPlainMesh(state, mesh, hasDisplacementMaps, parts);
}

Result<void> IgnisValidityProvider::ReadPlainMesh(AssetState& state, ObjectHandle mesh,
                                                  bool hasDisplacementMaps,
                                                  Array<StampedAsset>& parts) noexcept {
    StaticMeshBakeDisplacement displacement(detail::IgnisAllocator());
    if (hasDisplacementMaps) {
        Array<AssetId> dependencies(detail::IgnisAllocator());
        const Result<void> read =
            detail::ReadMeshDisplacement(packages_, state.id, mesh, displacement, dependencies);
        if (auto stamped = StampParts(dependencies, parts); !stamped) {
            return stamped;
        }

        if (!read) {
            return Result<void>::Failure(read.Error());
        }
    }

    auto borrowed = packages_.Registry().Resolve<StaticMesh>(packages_.Access(), mesh);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return ReadPlainShape(state, *value.Value(), displacement);
}

Result<void>
IgnisValidityProvider::ReadPlainShape(AssetState& state, const StaticMesh& mesh,
                                      const StaticMeshBakeDisplacement& displacement) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StaticMeshLodAdjustment adjustment;
    if (!mesh.lodGroup.IsNone() && hostProfile_.IsBound()) {
        auto profile = hostProfile_.Execute();
        if (!profile) {
            return Result<void>::Failure(profile.Error());
        }

        auto found = FindStaticMeshLodAdjustment(*profile.Value(), *names, mesh);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        adjustment = found.Value();
    }

    auto key = ComputeStaticMeshBakeShapeKey(registry, packages_.Access(), mesh, adjustment,
                                             &displacement);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    state.isAssembly = false;
    state.shapeKey = key.Value();
    state.lightmapResolution =
        EnforceStaticMeshLightmapRestrictionsFromSource(mesh, *names).lightMapResolution;
    return Result<void>::Success();
}

Result<void> IgnisValidityProvider::StampParts(const Array<AssetId>& dependencies,
                                               Array<StampedAsset>& parts) noexcept {
    for (const AssetId& asset : dependencies) {
        const StampedAsset part{asset, bake_validity::ReadAssetContentStamp(packages_, asset)};
        if (auto pushed = parts.TryPushBack(part); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> IgnisValidityProvider::ReadAssembly(AssetState& state, ObjectHandle mesh,
                                                 Array<StampedAsset>& parts) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    StaticMeshBakeOccluderInput input(allocator);
    Array<AssetId> dependencies(allocator);
    // LOD 그룹이 없으면 호스트 프로파일과 관계없으므로, 그것을 읽지 못해도 판정한다.
    const TargetProfile noProfile(allocator);
    Result<void> read =
        detail::ReadAssemblyMesh(packages_, state.id, mesh, noProfile, input, dependencies);
    if (read && input.UsesLodGroup() && hostProfile_.IsBound()) {
        // 프로파일을 읽지 못해도 기댄 에셋은 남겨, 그것이 달라지면 다시 읽는다.
        auto profile = hostProfile_.Execute();
        if (profile) {
            dependencies.Clear();
            read = detail::ReadAssemblyMesh(packages_, state.id, mesh, *profile.Value(), input,
                                            dependencies);
        } else {
            read = Result<void>::Failure(profile.Error());
        }
    }

    if (auto stamped = StampParts(dependencies, parts); !stamped) {
        return stamped;
    }

    if (!read) {
        return read;
    }

    state.isAssembly = true;
    state.shapeKey = input.ShapeKey();
    state.lightmapResolution = 0;
    return Result<void>::Success();
}

Result<void> IgnisValidityProvider::ReadPackage(AssetState& state, ObjectHandle package,
                                                Array<StampedAsset>& parts) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto object = registry.FindChild(access, package, "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    if (state.kind == AssetKind::Mesh) {
        return ReadMesh(state, object.Value(), parts);
    }

    auto data = registry.Resolve<LevelLightingData>(access, object.Value());
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    auto value = data.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto table = UniquePtr<LightingValidityTable>::TryMake(detail::IgnisAllocator(),
                                                           detail::IgnisAllocator());
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    if (auto assigned = table.Value()->Assign(*value.Value()); !assigned) {
        return assigned;
    }

    state.table = Move(table.Value());
    return Result<void>::Success();
}

} // namespace rocks
