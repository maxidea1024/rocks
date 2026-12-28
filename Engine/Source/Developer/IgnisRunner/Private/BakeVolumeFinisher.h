#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <IgnisCore/Volume/BakedVolumeKey.h>

#include "BakeUnitStore.h"
#include "StoredBakeUnit.h"

namespace rocks::ignis {

// 볼륨 단위 파일들을 후처리해 볼륨 파일로 바꾼다(Docs/Design/Ignis 14.18.7절). 조건이 같은 파일이
// 이미 있으면 다시 만들지 않는다. 스레드 수가 결과를 바꾸지 않는다.
//
// 예:
//   BakeVolumeFinisher finisher(input, pool, allocator);
//   const ErrorCode error = finisher.Finish();
//   ... finisher.Volume() ...
class BakeVolumeFinisher {
public:
    struct Input {
        const BakeScene& scene;
        const ContentHash& sceneRevision;
        // 볼륨 단위가 맨 뒤에 모여 있고, 단위의 벽돌 번호는 bricks의 자리다.
        Span<const BakeWorkUnit> units;
        // units마다의 해시다.
        Span<const StoredBakeUnit> stored;
        const BakeVolumeTree& tree;
        // tree 가운데 구운 벽돌이다. 비어 있지 않다.
        Span<const uint32> bricks;
        BakeUnitStore& store;
    };

    ROCKS_IGNISRUNNER_API BakeVolumeFinisher(const Input& input, BakeWorkSplitter& pool,
                                             Allocator& allocator) noexcept;

    // 벽돌 brickCount개를 끝내는 일의 양이다(진행률).
    ROCKS_IGNISRUNNER_API static uint64 WorkOf(usize brickCount) noexcept;

    // 한 번 부른다.
    //
    // 실패: CorruptData(단위 파일이 없거나 계산한 것과 다름), OutOfMemory, Cancelled, 쓰기 오류.
    ROCKS_IGNISRUNNER_API ErrorCode Finish() noexcept;

    // 볼륨 파일의 해시다. 성공한 뒤에만 있다.
    const Optional<ContentHash>& Volume() const noexcept {
        return volume_;
    }

    // 실패가 볼륨 파일을 쓰다 난 것인지다.
    bool HasWriteFailed() const noexcept {
        return hasWriteFailed_;
    }

private:
    ErrorCode MakeKey(BakedVolumeKey& out) const noexcept;
    ErrorCode ReadUnits(BakeVolumeField& field) noexcept;
    ErrorCode ReadUnit(uint32 unit, BakeVolumeField& field) noexcept;
    ErrorCode Write(const BakedVolumeKey& key, BakeVolumeField& field) noexcept;

    Input input_;
    BakeWorkSplitter& pool_;
    Allocator& allocator_;
    // 볼륨 단위의 첫 번호다. 뒤는 모두 볼륨 단위다.
    uint32 firstUnit_ = 0;
    Optional<ContentHash> volume_;
    bool hasWriteFailed_ = false;
};

} // namespace rocks::ignis
