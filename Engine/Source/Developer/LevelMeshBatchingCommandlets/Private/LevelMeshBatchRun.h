#pragma once

#include "LevelMeshBatchArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <LevelMeshBatching/LevelMeshBatch.h>

namespace rocks::commandlet_host {

// 묶지 못했거나 --check에서 다른 묶음이 있을 때의 종료 코드다.
inline constexpr int32 LevelMeshBatchFailed = 1;

// 연 프로젝트에서 level-mesh-batch 한 번을 돌린다. session과 arguments는 이 객체보다 오래 산다.
class LevelMeshBatchRun {
public:
    LevelMeshBatchRun(EditSession& session, const LevelMeshBatchArguments& arguments,
                      CommandletOutput& output) noexcept;

    // 명령의 종료 코드다. 오류는 메모리 부족과 출력 실패다.
    Result<int32> Run() noexcept;

private:
    // 다룰 묶음 하나다.
    struct Target {
        explicit Target(Allocator& allocator) noexcept : name(allocator) {
        }

        AssetId level;
        // --check에서 아직 없는 prefab이면 null이다.
        AssetId prefab;
        // 출력에 쓰는 prefab 이름이다. 저장이 색인을 바꾸므로 사본이다.
        String name;
    };

    // 아래 단계의 반환은 ContinueCommand면 다음 단계로 가고, 아니면 명령의 종료 코드다. 그때 실패
    // 줄은 이미 썼다.
    Result<int32> LoadTypes() noexcept;
    Result<int32> ReadProjectSettings() noexcept;
    // --level과 --prefab의 묶음 하나다. 없는 prefab은 만든다(--check가 아닐 때).
    Result<int32> CollectGiven() noexcept;
    // --update-of의 묶음 모두다.
    Result<int32> CollectUsers() noexcept;

    Result<int32> CreatePrefab(StringView path, AssetId& id) noexcept;
    Result<void> AddTarget(AssetId level, AssetId prefab, StringView name) noexcept;

    // 묶음 하나를 다시 묶거나 견준다. 반환은 종료 코드다.
    Result<int32> BatchOne(const Target& target) noexcept;
    Result<int32> CheckOne(const Target& target, const LevelMeshBatchInput& input) noexcept;
    // `<이름>: <설명>` 줄을 표준 출력에 쓰고 code를 돌려준다.
    Result<int32> Tell(StringView name, StringView text, int32 code) noexcept;

    EditSession& session_;
    const LevelMeshBatchArguments& arguments_;
    CommandletOutput& output_;
    Allocator& allocator_;
    Array<Target> targets_;
};

} // namespace rocks::commandlet_host
