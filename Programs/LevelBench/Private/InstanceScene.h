#pragma once

#include <ModuleLoader/ModuleLoader.h>

namespace rocks::level_bench {

// 인스턴스 장면 하나의 크기다. instances는 모든 컴포넌트의 합이고 컴포넌트마다 Actor 하나다.
struct InstanceScene {
    uint32 instances = 0;
    uint32 components = 1;
};

// 인스턴스 메시 컴포넌트가 든 Level의 저장과 읽기를 두 형식으로 재어 표준 출력에 적는다
// (Docs/Design/PackedStructArray.ko.md 8절): 묶음(packed)과 원소마다 Record인 태그형(tagged).
// 태그형이 레벨 한도를 넘으면 그 줄에 한도 초과라고 적는다. 구간마다 다섯 번 재어 최솟값을 쓴다.
// 성공이면 0, 실패하면 실패한 자리의 번호를 돌려준다.
//
// 사용 예:
//   const int status = MeasureInstanceScene(context.Modules(), {1000000, 100});
int MeasureInstanceScene(ModuleLoader& modules, const InstanceScene& scene) noexcept;

} // namespace rocks::level_bench
