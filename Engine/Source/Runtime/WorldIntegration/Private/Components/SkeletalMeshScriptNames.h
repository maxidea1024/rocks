#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class SkeletalMeshComponent;

// 스크립트용 함수가 문자열과 이름을 바꾸는 도우미다(Docs/Design/AnimationComposition 6.11절,
// Docs/Design/AnimationGraph 20.2절). 이름은 World의 이름 pool에 있다. 스레드: 게임 스레드.
namespace skeletal_mesh_script {

// text의 이름이다. 없으면 pool에 넣는다. 빈 글자는 빈 이름이다. 오류: World에 없거나 World에 이름
// pool이 없으면 Unsupported, 이름 pool의 오류.
Result<Name> InternName(const SkeletalMeshComponent& mesh, StringView text) noexcept;

// text의 이름을 찾는다. 빈 글자, pool에 없는 이름, 이름 pool이 없으면 빈 이름이다. pool을 바꾸지
// 않는다. 다만 엔진의 이름인 "PostProcess"는 없으면 넣는다.
Name FindName(const SkeletalMeshComponent& mesh, StringView text) noexcept;

// 파라미터의 이름이나 경로를 찾는다. FindName과 같지만, 파라미터 경로의 전체 글자는 아무도 넣지
// 않으므로 경로를 이루는 이름이 모두 있으면 경로를 넣고 돌려준다. 넣지 못하면 Warning을 내고 빈
// 이름이다. 모르는 이름이 하나라도 있거나 그래프가 부를 수 있는 깊이보다 길면 넣지 않는다.
Name FindParameterPath(const SkeletalMeshComponent& mesh, StringView text) noexcept;

// name의 글자를 out에 쓴다. 빈 이름은 빈 글자다. 오류: World에 없거나 World에 이름 pool이 없으면
// Unsupported, 할당 실패.
Result<void> CopyNameText(const SkeletalMeshComponent& mesh, Name name, String& out) noexcept;

} // namespace skeletal_mesh_script

} // namespace rocks
