#pragma once

#include <Object/ObjectRegistry.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>

// 임시 Registry 묶기를 기록하는 시험 binder다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절 —
// 레벨·prefab 쪽 연결 시험이 함께 쓴다). Bind마다 횟수·Registry·그때 객체 수를 남기고, bindError가
// None이 아니면 그 오류로 실패한다. Release는 Bind한 Registry인지와 그때 객체 수를 남긴다. Bind한
// Registry의 TypeRegistry도 남긴다. 앞 묶음을 풀지 않은 채 다시 Bind하면 nested가 참이 된다.
//
// 사용 예(건 동안만 산다):
//   RecordingRegistryBinder binder;
//   HungRegistryBinder hung(types, binder);
//   REQUIRE(hung.ready);
namespace rocks::registry_binder_test {

class RecordingRegistryBinder final : public TemporaryRegistryBinder {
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

// binder를 types에 걸고, 소멸할 때 뗀다.
class HungRegistryBinder final {
public:
    HungRegistryBinder(TypeRegistry& types, const TemporaryRegistryBinder& binder) noexcept
        : ready(types.SetTemporaryRegistryBinder(&binder).IsOk()), types_(types) {
    }

    ~HungRegistryBinder() {
        if (ready) {
            (void)types_.SetTemporaryRegistryBinder(nullptr);
        }
    }

    HungRegistryBinder(const HungRegistryBinder&) = delete;
    HungRegistryBinder& operator=(const HungRegistryBinder&) = delete;

    const bool ready;

private:
    TypeRegistry& types_;
};

} // namespace rocks::registry_binder_test
