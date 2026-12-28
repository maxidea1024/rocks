#include "../Extract/LightValues.h"
#include "../Fingerprint/BakeFingerprints.h"
#include "../Fingerprint/InstanceValues.h"
#include "../IgnisAllocator.h"
#include "../OpenPackages.h"
#include "AssetStamp.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <TargetProfiles/TargetProfile.h>

// 구운 조명의 유효성 판정이다(Docs/Design/Ignis 14.9.10절 "provider").
namespace rocks {

namespace ignis_validity_provider {

namespace {

constexpr LogCategory LogIgnisValidity{"Ignis"};

} // namespace

} // namespace ignis_validity_provider

struct IgnisValidityProvider::AssetState {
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
    // 마지막으로 읽은 내용의 표식이다.
    bake_validity::AssetStamp stamp;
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
    // 다른 프로그램이 파일을 쥐고 있으면 Busy나 DependencyFailed(FileErrorCode)로 온다.
    // StaleHandle은 색인이 아직 새 파일을 모른다는 뜻이다.
    switch (error) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::Busy:
    case ErrorCode::DependencyFailed:
    case ErrorCode::IoError:
    case ErrorCode::StaleHandle:
        return true;
    default:
        return false;
    }
}

void IgnisValidityProvider::Update(uint32 reads, uint32 checks) noexcept {
    ++updateCount_;
    const usize count = assets_.Size();
    const usize checked = checks < count ? checks : count;
    for (usize step = 0; step < checked; ++step) {
        cursor_ = cursor_ < count ? cursor_ : 0;
        AssetState& state = *assets_[cursor_];
        ++cursor_;
        if (state.queued || updateCount_ < state.retryAt) {
            continue;
        }

        if (!state.known || state.retryAt != 0 ||
            !(bake_validity::ReadAssetStamp(packages_, state.id) == state.stamp)) {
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
    if (state == nullptr || !state->known || state->error != ErrorCode::None) {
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

    auto made = UniquePtr<AssetState>::TryMake(detail::IgnisAllocator());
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
    const bool hadTable = state.table.Get() != nullptr;
    // 읽기 전의 표식이다. 읽는 사이에 바뀌었으면 다음에 다시 읽는다.
    const bake_validity::AssetStamp stamp = bake_validity::ReadAssetStamp(packages_, state.id);
    auto read = ReadValue(state);
    if (!read && IsPassingFailure(read.Error())) {
        // ReadValue는 실패하면 값을 바꾸지 않는다.
        Postpone(state, read.Error());
        return false;
    }

    state.stamp = stamp;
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
    const bool isDifferent =
        !(oldKey == state.shapeKey) || oldResolution != state.lightmapResolution;
    return !known || wasFailed != !read || (read && isDifferent);
}

Result<void> IgnisValidityProvider::ReadValue(AssetState& state) noexcept {
    using namespace ignis_validity_provider;
    if (const EditorPackageInfo* info = packages_.Find(state.id)) {
        return ReadPackage(state, info->package);
    }

    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages_, before); !listed) {
        return listed;
    }

    auto opened = packages_.Open(state.id);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto read = ReadPackage(state, opened.Value());
    // 닫지 못해도 읽은 값은 맞다. 남은 패키지는 열린 채로 있을 뿐이다.
    if (auto closed = packages_.CloseTemporary(before.View()); !closed) {
        Log::Warning(LogIgnisValidity,
                     "A package opened for the lighting validity check could not be closed: "
                     "{Error}; it stays open",
                     ErrorCodeName(closed.Error()));
    }

    return read;
}

Result<void> IgnisValidityProvider::ReadPackage(AssetState& state, ObjectHandle package) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto object = registry.FindChild(access, package, "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    if (state.kind == AssetKind::Mesh) {
        auto mesh = registry.Resolve<StaticMesh>(access, object.Value());
        if (!mesh) {
            return Result<void>::Failure(mesh.Error());
        }

        auto value = mesh.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        NamePool* names = registry.Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        StaticMeshLodAdjustment adjustment;
        if (!value.Value()->lodGroup.IsNone() && hostProfile_.IsBound()) {
            auto profile = hostProfile_.Execute();
            if (!profile) {
                return Result<void>::Failure(profile.Error());
            }

            auto found = FindStaticMeshLodAdjustment(*profile.Value(), *names, *value.Value());
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            adjustment = found.Value();
        }

        auto key = ComputeStaticMeshBakeShapeKey(registry, access, *value.Value(), adjustment);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        state.shapeKey = key.Value();
        state.lightmapResolution =
            EnforceStaticMeshLightmapRestrictionsFromSource(*value.Value(), *names)
                .lightMapResolution;
        return Result<void>::Success();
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
