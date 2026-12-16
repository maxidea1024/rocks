#pragma once

#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <World/World.h>

// 임시 Registry 묶기를 기록하는 시험 binder다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절
// LP8a·LP8b — 레벨 쪽 연결 시험이 함께 쓴다). Bind마다 횟수·Registry·그때 객체 수를 남기고,
// bindError가 None이 아니면 그 오류로 실패한다. Release는 Bind한 Registry인지와 그때 객체 수를
// 남긴다. Bind한 Registry의 TypeRegistry도 남긴다(어느 Engine의 binder인지 — LP8b). 앞 묶음을 풀지
// 않은 채 다시 Bind하면 nested가 참이 된다(계약 위반 표지).
namespace rocks::level_script_test {

class RecordingLevelScriptBinder final : public LevelScriptRegistryBinder {
public:
    Result<void> Bind(ObjectRegistry& registry) const noexcept override {
        ++binds;
        bindRegistry = &registry;
        bindTypes = &registry.Types();
        bindLiveObjects = registry.Stats().liveObjects;
        nested = nested || bound;
        if (bindError != ErrorCode::None) {
            return Result<void>::Failure(bindError);
        }

        bound = true;
        return Result<void>::Success();
    }

    void Release(ObjectRegistry& registry) const noexcept override {
        ++releases;
        releaseMatches = releaseMatches && &registry == bindRegistry;
        releaseLiveObjects = registry.Stats().liveObjects;
        bound = false;
    }

    ErrorCode bindError = ErrorCode::None;
    mutable uint32 binds = 0;
    mutable uint32 releases = 0;
    mutable const ObjectRegistry* bindRegistry = nullptr;
    mutable const TypeRegistry* bindTypes = nullptr;
    mutable uint32 bindLiveObjects = 0;
    mutable uint32 releaseLiveObjects = 0;
    mutable bool releaseMatches = true;
    mutable bool bound = false;
    mutable bool nested = false;
};

} // namespace rocks::level_script_test
