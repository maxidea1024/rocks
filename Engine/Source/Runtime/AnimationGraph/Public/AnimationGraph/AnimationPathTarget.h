#pragma once

#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Allocator;
class NamePool;
struct AnimationCallSettings;
struct AnimationGraphData;

// 경로가 가리키는 곳이다(Docs/Design/AnimationGraph 19.8절).
struct AnimationPathTarget {
    // 경로가 Layer 노드를 지난다. 레이어는 실행 중에 바뀌므로 그 안에 무엇이 있는지는 재생하고 있는
    // 인스턴스만 안다. 그때 아래는 비어 있다.
    bool passesLayer = false;
    // name이 있을 그래프다. main이 살아 있는 동안 유효하다.
    const AnimationGraphData* graph = nullptr;
    // graph를 부르는 노드의 설정이다. 주 그래프면 nullptr이다.
    const AnimationCallSettings* caller = nullptr;
    // 경로의 마지막 이름이다. graph에 그런 이름이 있는지는 확인하지 않는다.
    Name name;
};

// "Upper/Aim/Recoil"의 앞 이름들을 부르는 노드로 보고 main에서부터 따라간다. 인스턴스가 없어도 쓸
// 수 있다.
//
// 사용 예:
//   auto target = ResolveAnimationPath(*data, path);
//   if (target && !target.Value().passesLayer) {
//       const uint32 index = target.Value().graph->program->FindParameter(target.Value().name);
//   }
//
// root는 main의 경로다. 후처리 그래프면 AnimationPostProcessPathName이고, path도 그것으로 시작해야
// 한다.
//
// 오류: 도중의 이름을 가진 부르는 노드가 없거나, path가 root로 시작하지 않거나, 경로에 빈 이름이
// 있음 NotFound, NamePool의 오류.
ROCKS_ANIMATIONGRAPH_API Result<AnimationPathTarget>
ResolveAnimationPath(const AnimationGraphData& main, Name path, StringView root = {}) noexcept;

// "Upper/Aim"과 "Recoil"을 "Upper/Aim/Recoil"로 잇는다. outer가 비어 있으면 name 그대로다. 이은
// 이름은 names에 남는다. 오류: 할당 실패, NamePool의 오류.
ROCKS_ANIMATIONGRAPH_API Result<Name> JoinAnimationPath(NamePool& names, Allocator& allocator,
                                                        Name outer, Name name) noexcept;

// path가 후처리 그래프의 것인지다: "PostProcess/LookAt"은 참이고 "PostProcess"는 거짓이다. 다른
// pool의 이름이면 거짓이다.
ROCKS_ANIMATIONGRAPH_API bool IsPostProcessAnimationPath(NamePool& names, Name path) noexcept;

// path에서 후처리 그래프의 앞을 뗀 이름이다: "PostProcess/Jump"는 "Jump", "PostProcess"는 빈
// 이름이다. 후처리의 것이 아니면 비어 있다. 경로가 아니라 이름을 받는 전이 요청에 쓴다. 오류:
// "PostProcess/"나 "PostProcess/None"처럼 뒤가 빈 이름이면 InvalidArgument, NamePool의 오류.
ROCKS_ANIMATIONGRAPH_API Result<Optional<Name>> TakePostProcessAnimationPath(NamePool& names,
                                                                             Name path) noexcept;
// 위와 같지만 pool에 이름을 더하지 않는다. 이미 보낸 것을 지울 때 쓴다. 오류: 위의 것과, 뒤의
// 이름이 pool에 없음 NotFound.
ROCKS_ANIMATIONGRAPH_API Result<Optional<Name>> FindPostProcessAnimationPath(NamePool& names,
                                                                             Name path) noexcept;

// 경로가 지나는 부르는 노드의 수다. 주 그래프의 이름이면 0이다. 바깥 레이어부터 넣을 때 쓴다. 다른
// pool의 이름이면 0이다.
ROCKS_ANIMATIONGRAPH_API uint32 AnimationPathDepth(NamePool& names, Name path) noexcept;

// path가 outer 안의 경로인지다: "Upper/Aim"은 "Upper" 안에 있다. 같은 경로면 거짓이다.
ROCKS_ANIMATIONGRAPH_API bool IsInsideAnimationPath(NamePool& names, Name path,
                                                    Name outer) noexcept;

} // namespace rocks
