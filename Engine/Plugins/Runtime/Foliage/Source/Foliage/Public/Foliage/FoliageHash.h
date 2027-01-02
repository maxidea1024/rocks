#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

// 식생의 값을 정하는 해시다(splitmix64의 마무리). 색 난수, 밀도 순위, 절차 배치의 난수가 여기서
// 나온다. 저장하는 값과 숲의 모양이 이 결과이므로 식을 바꾸지 않는다. MixHash(Core/Hash/
// TypeHash.h)는 실행 중의 분포용이라 바뀔 수 있어 쓰지 않는다.
//
// 사용 예:
//   const uint64 seed = AddFoliageHash(AddFoliageHash(0, type), step);
constexpr uint64 AddFoliageHash(uint64 hash, uint64 value) noexcept {
    uint64 mixed = hash + 0x9e3779b97f4a7c15ull + value;
    mixed ^= mixed >> 30;
    mixed *= 0xbf58476d1ce4e5b9ull;
    mixed ^= mixed >> 27;
    mixed *= 0x94d049bb133111ebull;
    return mixed ^ (mixed >> 31);
}

constexpr uint64 AddFoliageHash(uint64 hash, const AssetId& asset) noexcept {
    return AddFoliageHash(AddFoliageHash(hash, asset.value.high), asset.value.low);
}

} // namespace rocks
