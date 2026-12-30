#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

// 패치가 병합에 넣는 값을 차례로 해시에 넣는다(Docs/Design/Terrain 15.7절). 값의 순서가 같아야
// 해시가 같다. 결과는 0이 아니다(0은 "그 종류를 바꾸지 않음"이다).
//
// 사용 예:
//   TerrainPatchStateKey key(TerrainPatchSet::Version, TerrainMergeKind::Heightmap);
//   key.Add(patch.layer);
//   const ContentHash state = key.Finish();
class TerrainPatchStateKey {
public:
    TerrainPatchStateKey(uint32 version, TerrainMergeKind kind) noexcept {
        Add(version);
        Add(static_cast<uint8>(kind));
    }

    // T는 수다. −0은 0으로 넣는다.
    template <class T>
    void Add(T value) noexcept {
        static_assert(IsArithmeticV<T>, "only plain numbers are hashed as bytes");
        if (value == T{}) {
            value = T{};
        }

        hasher_.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
    }

    void Add(const Guid& value) noexcept {
        Add(value.high);
        Add(value.low);
    }

    void Add(const ContentHash& value) noexcept {
        hasher_.Update(Span<const uint8>(value.bytes));
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    ContentHasher hasher_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
