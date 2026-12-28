#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::math {

// 저장한 표 값(probabilities·aliases — 같은 길이, WeightedAliasTable이 만든 것)에서 원소 번호를
// 뽑는다(UE GetEntryIndex). WeightedAliasTable::Pick과 같은 찾기이고, 쿠킹 데이터를 표 객체로
// 옮기지 않고 읽는 쪽(메시 면적 가중 표)이 쓴다. r0·r1과 자르기는 Pick과 같다. 빈 표는 −1이다.
//
// 사용 예:
//   const int32 triangle = PickWeightedAlias(data.probabilities.View(), data.aliases.View(), r0,
//   r1);
//
// 스레드: 읽기만 한다.
ROCKS_CORE_API int32 PickWeightedAlias(Span<const float> probabilities, Span<const int32> aliases,
                                       float r0, float r1) noexcept;

// 가중치 n개에서 원소 하나를 O(1)로 뽑는 alias 표다(UE FWeightedRandomSampler — Vose 방법,
// Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md). 원소 i가 뽑힐 확률은
// 가중치 i / 가중치 합이다. 만들기는 O(n)이고 찾기는 난수 둘로 한 칸을 본다. 정적 메시 면적 가중
// 표와 Plume 메시 포트가 함께 쓴다.
//
// 사용 예(넓이로 삼각형 고르기):
//   math::WeightedAliasTable table(allocator);
//   if (auto built = table.Build(areas); !built) {
//       return built;
//   }
//
//   const int32 triangle = table.Pick(random0, random1);   // 두 난수는 [0, 1)
//
// 값은 UE와 bit 단위로 같다: 합은 index 차례 float 덧셈, 비율은 n / 합, 스택은 끝에서부터
// 채운다. 합이 0이면(모두 0) 모든 원소가 같은 확률이다(UE와 같다).
//
// 스레드: Build·Assign은 한 스레드에서 한다. 그 뒤 Pick과 읽기는 어느 스레드에서도 된다.
// 수명: allocator는 표보다 오래 살아야 한다.
class ROCKS_CORE_API WeightedAliasTable final {
public:
    explicit WeightedAliasTable(Allocator& allocator) noexcept;

    WeightedAliasTable(WeightedAliasTable&&) noexcept = default;
    WeightedAliasTable& operator=(WeightedAliasTable&&) noexcept = default;
    WeightedAliasTable(const WeightedAliasTable&) = delete;
    WeightedAliasTable& operator=(const WeightedAliasTable&) = delete;
    ~WeightedAliasTable() noexcept = default;

    // weights로 표를 새로 만든다(UE Initialize). 가중치가 없으면 빈 표다.
    // 오류: 음수·NaN·무한 가중치, 합이 float 범위를 넘음(무한), int32로 셀 수 없는 수는
    // InvalidArgument, 할당 실패는 OutOfMemory다. 실패하면 표는 그대로다.
    [[nodiscard]] Result<void> Build(Span<const float> weights) noexcept;

    // 원소 번호를 뽑는다(UE GetEntryIndex). r0은 칸을, r1은 그 칸의 원소와 alias 중 하나를
    // 고른다. 둘 다 [0, 1)이어야 한다. r0 × 원소 수는 [0, 원소 수 − 1]로 자른다(NaN은 0).
    // 빈 표는 −1이다.
    int32 Pick(float r0, float r1) const noexcept;

    int32 Count() const noexcept {
        return static_cast<int32>(probabilities_.Size());
    }

    // 가중치 합이다(빈 표는 0).
    float TotalWeight() const noexcept {
        return totalWeight_;
    }

    // 칸마다 그 칸의 원소를 고를 확률이다([0, 1]).
    Span<const float> Probabilities() const noexcept {
        return probabilities_.View();
    }

    // 칸마다 r1이 확률 이상일 때 고르는 원소 번호다.
    Span<const int32> Aliases() const noexcept {
        return aliases_.View();
    }

    // 저장했던 표(Probabilities·Aliases·TotalWeight)를 그대로 넣는다(쿠킹 결과 읽기).
    // 오류: 두 길이가 다름, int32로 셀 수 없음, 확률이 [0, 1] 밖(NaN 포함), alias가 범위 밖, 합이
    // 음수·NaN·무한이면 CorruptData, 할당 실패는 OutOfMemory다. 실패하면 표는 그대로다.
    [[nodiscard]] Result<void> Assign(Span<const float> probabilities, Span<const int32> aliases,
                                      float totalWeight) noexcept;

private:
    Array<float> probabilities_;
    Array<int32> aliases_;
    float totalWeight_ = 0.0f;
};

} // namespace rocks::math
