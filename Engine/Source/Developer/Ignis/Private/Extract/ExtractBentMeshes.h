#pragma once

#include "ExtractState.h"

namespace rocks::bake_extract {

// 스플라인으로 휘는 컴포넌트마다(MeshComponent::bend가 0이 아님) 휜 메시를 만들어 state.meshes에
// 더하고 컴포넌트의 mesh를 그 번호로 바꾼다(Docs/Design/Ignis 14.8.8절). 같은 메시를
// 같은 곡선으로 휘는 컴포넌트는 하나를 나눠 쓴다. 뒤 단계는 휜 메시를 여느 메시와 같게 다룬다.
//
// 곧은 메시를 빌드하고 라이트맵 UV를 검사한 뒤, 인스턴스를 만들기 전에 부른다. 쓸 수 없는 메시의
// 컴포넌트는 그대로 둔다. 게임 스레드에서 부르고, 정점을 휘는 일은 scheduler가 있으면 나눠 한다.
// 오류: 할당 실패, 객체 접근 오류, Cancelled.
Result<void> BendMeshes(ExtractState& state) noexcept;

} // namespace rocks::bake_extract
