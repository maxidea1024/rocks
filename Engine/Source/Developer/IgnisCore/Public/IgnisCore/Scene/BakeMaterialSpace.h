#pragma once

#include <Base/Types.h>

namespace rocks {

// 머티리얼 조합의 표면 데이터 공간이다(Docs/Design/Ignis 6.3절·14.9.1절 "공간 판정"). 추출이 번역
// 모듈을 훑어 정한다(사람이 고르지 않는다).
// - Material: 재질 공간. 조합마다 표면 하나를 hit UV0으로 표본한다(인스턴스 값을 읽지 않음).
// - Instance: 인스턴스 공간. 그 조합을 쓰는 (인스턴스, section)마다 표면을 만든다(정점 색·world
//   위치·UV1 등 인스턴스 값을 읽음).
enum class BakeMaterialSpace : uint8 {
    Material = 0,
    Instance = 1
};

} // namespace rocks
