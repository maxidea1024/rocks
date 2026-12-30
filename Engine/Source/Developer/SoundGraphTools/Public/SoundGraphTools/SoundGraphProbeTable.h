#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <SoundGraph/SoundGraphTypes.h>

// 문서의 출력 핀마다 값이 나오는 곳이다(Docs/Design/AudioSystem 3.60b.4절). 편집기가 재생 중인
// 그래프의 핀 값을 볼 때 쓴다. 프로그램에는 넣지 않는다.
//
// 사용 예:
//   SoundGraphProbeTable table(allocator);
//   auto program = CompileSoundGraph(input, allocator, diagnostics, &table);
//   if (const SoundGraphPinOrigin* origin = table.Find(node, pin); origin && !origin->fixed) {
//       // origin->probe를 SoundGraphProbeSet::TryCreate에 넘긴다
//   }
namespace rocks::soundgraph {

struct SoundGraphPinOrigin {
    // 문서 노드와 그 출력 핀이다.
    Guid node{};
    Name pin;
    SoundPinType type = SoundPinType::Float;
    // 컴파일 때 정해진 고정 값이다(참이면 value, 거짓이면 probe를 본다). Clip·String·배열은
    // 프로그램 테이블의 번호다.
    bool fixed = false;
    SoundGraphProbe probe;
    SoundValue value;
};

struct ROCKS_SOUNDGRAPHTOOLS_API SoundGraphProbeTable {
    explicit SoundGraphProbeTable(Allocator& allocator) noexcept : origins(allocator) {
    }

    // 출력 핀의 출처다. 프로그램에 없는 노드(가지치기로 빠짐)나 값이 없는 핀이면 null이다. 주소는
    // 테이블을 바꿀 때까지 유효하다.
    const SoundGraphPinOrigin* Find(Guid node, Name pin) const noexcept;

    // 같은 프로그램에서 두 테이블이 핀마다 같은 곳을 가리키는지다.
    bool IsSame(const SoundGraphProbeTable& other) const noexcept;

    // node의 GuidLess 순이고 (node, pin)은 하나씩이다.
    Array<SoundGraphPinOrigin> origins;
};

} // namespace rocks::soundgraph
