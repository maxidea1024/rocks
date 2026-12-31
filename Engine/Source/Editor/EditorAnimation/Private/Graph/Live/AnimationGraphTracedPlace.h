#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

struct AnimationGraphTrace;

} // namespace rocks

namespace rocks::editor {

// 도는 그래프들 가운데 창의 그래프가 있는 자리다(Docs/Design/AnimationGraph 26.5절). 같은 그래프를
// 여러 곳에서 부르면 자리마다 다르다.
//
// 사용 예:
//   const uint32 graph = place.Find(trace);
//   if (graph != NoAnimationGraphLiveIndex) { ... trace.graphs[graph] ... }
struct AnimationGraphTracedPlace {
    // trace.graphs의 번호다. 없으면 NoAnimationGraphLiveIndex다. 경로에 다른 그래프가
    // 들어왔으면(레이어를 바꿈) 없는 것이다.
    uint32 Find(const AnimationGraphTrace& trace) const noexcept;

    // 참이면 path와 에셋을 보지 않고 가장 바깥의 그래프다. 창의 미리 보기는 늘 그 그래프를
    // 재생한다.
    bool isOutermost = true;
    // AnimationTracedGraph::path의 글이다. 대소문자를 가리지 않는다. 쓰는 동안 산다.
    StringView path{};
    // 창의 그래프와 그 미리 보기 사본이다. 사본이 없으면 둘이 같다.
    AssetId asset{};
    AssetId copy{};
};

// graph가 place의 에셋인지다.
constexpr bool IsAnimationGraphOf(const AnimationGraphTracedPlace& place, AssetId graph) noexcept {
    return graph == place.asset || graph == place.copy;
}

} // namespace rocks::editor
