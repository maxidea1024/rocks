#include "IsBakeCurrent.h"

#include "../Fingerprint/BakeFingerprints.h"
#include "../IgnisAllocator.h"
#include "../Lightmap/FindPublishLevel.h"
#include "../OpenPackages.h"
#include "../Publish/PublishTarget.h"
#include "../Publish/VisitLightingData.h"

#include <Ignis/BakeExtractResult.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::bake_session {

namespace IsBakeCurrent_cpp {

namespace {

bool HasNoLighting(const LevelLightingData& data) noexcept {
    return data.atlases.IsEmpty() && data.instances.IsEmpty() && data.lights.IsEmpty() &&
           data.volumes.IsEmpty();
}

// 저장된 결과의 주인이 지금 장면과 같은지다. 장면에 없는 키는 입력 지문이 본다. 두 표 모두 키
// 순이다.
bool HasSameOwners(const LevelLightingData& data, const BakeExtractResult& extracted) noexcept {
    const Array<BakeInstance>& instances = extracted.scene.instances;
    usize at = 0;
    for (const LightmapInstanceEntry& entry : data.instances) {
        while (at < instances.Size() && LightBakeKeyLess(instances[at].key, entry.key)) {
            ++at;
        }

        if (at < instances.Size() && instances[at].key == entry.key &&
            !(extracted.instanceOwners[at] ==
              BakeInstanceOwner{entry.owner, entry.ownerIsPlacement})) {
            return false;
        }
    }

    return true;
}

// 게시할 항목이 모두 있는지다. 라이트맵 없는 가림 물체의 항목(9.6절)을 쓰기 전에 구운 자료에는
// 그 항목이 없고, 지문으로는 알 수 없다. 두 표 모두 (key, lod) 순이다.
bool HasEveryInstance(const LevelLightingData& data, const BakeExtractResult& extracted,
                      uint32 level) noexcept {
    const Array<BakeInstance>& instances = extracted.scene.instances;
    usize at = 0;
    for (usize number = 0; number < instances.Size(); ++number) {
        if (extracted.instanceFingerprints[number] == 0 ||
            bake_publish::FindPublishLevel(extracted, extracted.instanceLevels[number]) != level) {
            continue;
        }

        if (at == data.instances.Size() || !(data.instances[at].key == instances[number].key) ||
            data.instances[at].lod != instances[number].lod) {
            return false;
        }

        ++at;
    }

    return at == data.instances.Size();
}

bool IsDataCurrent(const LevelLightingData& data, const BakeExtractResult& extracted, uint32 level,
                   StringView workerVersion, bool isStreaming) noexcept {
    if (!data.Validate()) {
        return false;
    }

    if (extracted.status == BakeExtractStatus::Disabled) {
        return HasNoLighting(data);
    }

    // 항목과 Level마다의 지문은 모두 bakeFingerprint에 들어 있다.
    return data.fingerprintVersion == bake_extract::BakeFingerprintVersion &&
           data.bakeFingerprint == extracted.bakeFingerprint &&
           data.backendVersion.View() == workerVersion &&
           data.bakedSettings == LightBakeWorldSettingsFrom(extracted.scene.settings) &&
           HasEveryInstance(data, extracted, level) &&
           (!isStreaming || HasSameOwners(data, extracted));
}

// 자료를 열어 fn(data)의 답을 돌려준다. 열 수 없으면 거짓, 텍스처가 하나라도 사라졌으면
// whenIncomplete다.
template <class Fn>
Result<bool> TestData(EditorPackageSet& packages, AssetId id, bool whenIncomplete,
                      Fn&& fn) noexcept {
    bool answer = false;
    auto visited = bake_publish::VisitLightingData(
        packages, id, [&](const LevelLightingData& data, const EditorPackageInfo& info) noexcept {
            answer = packages.FirstUnresolved(info) == nullptr ? fn(data) : whenIncomplete;
        });
    return visited ? Result<bool>::Success(answer) : Result<bool>::Failure(visited.Error());
}

Result<bool> IsLevelCurrent(EditorPackageSet& packages, const BakeExtractResult& extracted,
                            uint32 level, StringView workerVersion, bool isStreaming) noexcept {
    bake_publish::PublishTarget target(detail::IgnisAllocator());
    auto resolved =
        bake_publish::ResolvePublishTarget(packages, extracted.publishLevels[level], target);
    if (!resolved || (!target.isShared && (target.isNewData || !target.isLinked))) {
        // 한 번도 굽지 않은 Level에는 지울 조명이 없다.
        const bool isCurrent =
            extracted.status == BakeExtractStatus::Disabled && resolved && !target.isLinked;
        return !resolved && resolved.Error() == ErrorCode::OutOfMemory
                   ? Result<bool>::Failure(ErrorCode::OutOfMemory)
                   : Result<bool>::Success(isCurrent);
    }

    // 다른 Level과 함께 쓰는 자료도 지금 장면의 것이면 화면의 조명이 맞다.
    const AssetId linked =
        target.isShared ? bake_publish::FindLinkedData(packages, extracted.publishLevels[level])
                        : target.data;
    return TestData(packages, linked, false, [&](const LevelLightingData& data) noexcept {
        return IsDataCurrent(data, extracted, level, workerVersion, isStreaming);
    });
}

bool HasSameLevels(const LevelLightingData& data, const BakeExtractResult& extracted) noexcept {
    if (data.bakedLevels.Size() != extracted.bakedLevels.Size() ||
        data.bakedLevelInstances.Size() != extracted.bakedLevelInstances.Size()) {
        return false;
    }

    for (usize index = 0; index < data.bakedLevels.Size(); ++index) {
        if (data.bakedLevels[index] != extracted.bakedLevels[index].value) {
            return false;
        }
    }

    for (usize index = 0; index < data.bakedLevelInstances.Size(); ++index) {
        if (data.bakedLevelInstances[index] != extracted.bakedLevelInstances[index]) {
            return false;
        }
    }

    return true;
}

bool IsDataStale(const LevelLightingData& data, const BakeExtractResult& extracted) noexcept {
    if (extracted.status == BakeExtractStatus::Disabled) {
        return data.Validate() && !HasNoLighting(data);
    }

    return data.Validate() && HasSameLevels(data, extracted) &&
           (data.fingerprintVersion != bake_extract::BakeFingerprintVersion ||
            data.bakeFingerprint != extracted.bakeFingerprint);
}

Result<bool> IsLevelStale(EditorPackageSet& packages, const BakeExtractResult& extracted,
                          AssetId level) noexcept {
    // 쓸 수 있는지는 보지 않는다. 읽기 전용인 자료도 낡을 수 있다.
    const AssetId data = bake_publish::FindLinkedData(packages, level);
    if (data.IsNull()) {
        return Result<bool>::Success(false);
    }

    return TestData(packages, data, true, [&](const LevelLightingData& lighting) noexcept {
        return IsDataStale(lighting, extracted);
    });
}

} // namespace

} // namespace IsBakeCurrent_cpp

Result<bool> IsBakeCurrent(EditorPackageSet& packages, const BakeExtractResult& extracted,
                           StringView workerVersion, bool isStreaming) noexcept {
    using namespace IsBakeCurrent_cpp;
    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages, before); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    auto current = Result<bool>::Success(true);
    for (uint32 level = 0; level < extracted.publishLevels.Size() && current && current.Value();
         ++level) {
        current = IsLevelCurrent(packages, extracted, level, workerVersion, isStreaming);
    }

    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        return Result<bool>::Failure(closed.Error());
    }

    return current;
}

Result<bool> IsSceneCurrent(World& world, EditorPackageSet& packages,
                            const BakeExtractResult& extracted, StringView workerVersion) noexcept {
    bool isStreaming = false;
    if (auto read =
            world.WithWorldSettings<WorldSettings>([&](const WorldSettings& settings) noexcept {
                isStreaming = settings.streaming.enabled;
            });
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    return IsBakeCurrent(packages, extracted, workerVersion, isStreaming);
}

Result<void> ListStaleLevels(EditorPackageSet& packages, const BakeExtractResult& extracted,
                             Array<AssetId>& out) noexcept {
    using namespace IsBakeCurrent_cpp;
    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages, before); !listed) {
        return listed;
    }

    auto added = Result<void>::Success();
    for (const AssetId& level : extracted.bakedLevels) {
        if (extracted.publishLevels.Contains(level)) {
            continue;
        }

        auto isStale = IsLevelStale(packages, extracted, level);
        if (!isStale) {
            added = Result<void>::Failure(isStale.Error());
            break;
        }

        if (isStale.Value()) {
            added = out.TryPushBack(level);
            if (!added) {
                break;
            }
        }
    }

    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        return closed;
    }

    return added;
}

} // namespace rocks::bake_session
