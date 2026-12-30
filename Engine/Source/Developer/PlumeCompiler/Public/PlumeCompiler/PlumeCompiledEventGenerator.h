#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDataSetLayout.h>

// 시스템 합성 결과 이미터의 이벤트 생성기 하나다(Docs/Design/Plume/08-Simulation/
// 08.21-Pu5gEvents.ko.md 8.21.3절 이벤트 layout — 결과 형식 6의 EventGenerators 칸).
// - name: 이벤트 이름 글(WriteEvent eventType)이다. 이미터 안 생성기는 이름 바이트 차례다.
// - layout: 생성기 payload 배치(WriteEvent variables 차례 — 이름·타입)다. 생성·갱신이 같은
//   이름을 쓰면 둘의 layout이 같다(다르면 EventLayoutMismatch).
// - spawnDataSet·updateDataSet: 입자 생성·갱신 스크립트 프로그램의 데이터셋 번호다(-1 = 그
//   스크립트가 쓰지 않음, 둘 다 -1인 생성기는 없다). 보간 생성 이미터의 spawnDataSet은 link
//   결과 번호다(갱신만 쓰는 이벤트도 link 생성 프로그램에 있다 — 공유 생성기).
// 이름과 layout을 글로 두므로 결과 형식 쓰기에 이름 등록표가 필요 없다(런타임
// PlumeCompiledEventGeneratorData와 같은 꼴).
//
// 사용 예:
//   for (const PlumeCompiledEventGenerator& generator : slot.eventGenerators) {
//       AllocateEventBuffer(generator.layout);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 글은 만든 allocator의 것이다).
namespace rocks {

struct PlumeCompiledEventGenerator {
    explicit PlumeCompiledEventGenerator(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeDataSetLayout layout;
    int32 spawnDataSet = -1;
    int32 updateDataSet = -1;
};

} // namespace rocks
