#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class IkRig;
class NamePool;
struct FullBodyIkSettings;
struct RigTemplateMatch;

// 템플릿을 맞춘 결과를 rig에 적는다(Docs/Design/IkRig 6.5절). match는 MatchRigTemplate이 찾은
// 것이다. 창은 이 함수들을 기록 하나 안에서 부른다. 오류가 나면 앞의 것은 적힌 채이므로 기록째
// 되돌린다.
//
//   auto match = MatchRigTemplate(hierarchy, names, allocator);
//   ApplyRigTemplateChains(rig, match.Value());
//
//   Array<Name> goals(allocator);
//   Array<Name> looseChains(allocator);
//   AddRigTemplateGoals(rig, match.Value(), names, goals, looseChains);
//   ApplyRigTemplateSolver(solver.settings, match.Value(), goals.View());

// 있던 사슬을 모두 템플릿의 것으로 바꾸고 골반과 루트를 정한다. 사슬에 이어 둔 목표는 끝 본이 같은
// 새 사슬에 옮긴다. 템플릿이 정한 목표의 이름은 적지 않는다(아직 없는 목표다). match가 비었으면
// 아무것도 하지 않는다. 오류: OutOfMemory(rig는 그대로다).
ROCKS_IKRIGTOOLS_API Result<void> ApplyRigTemplateChains(IkRig& rig,
                                                         const RigTemplateMatch& match) noexcept;

// 템플릿의 목표가 있는 사슬마다 목표를 정해 goals에 더한다. rig의 같은 이름 사슬에 이어 둔 목표,
// 템플릿의 끝 본에 있는 첫 목표, 새 목표 차례다. 정한 목표를 rig의 사슬에 적고, 같은 이름의 사슬이
// rig에 없으면 템플릿 사슬의 이름을 looseChains에 더한다. 골반이 있으면 템플릿이 정한 본을 솔버에서
// 뺀다. 오류: pool의 오류, OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<void> AddRigTemplateGoals(IkRig& rig, const RigTemplateMatch& match,
                                                      NamePool& names, Array<Name>& goals,
                                                      Array<Name>& looseChains) noexcept;

// 전신 솔버에 goals를 잇고 리타깃에 맞는 값을 적는다. 이미 있는 목표와 본의 줄은 고친다. 골반이
// 없으면 목표만 잇고 거짓을 준다. 이때는 사용자가 시작 본을 골라야 한다. 오류: OutOfMemory.
ROCKS_IKRIGTOOLS_API Result<bool> ApplyRigTemplateSolver(FullBodyIkSettings& settings,
                                                         const RigTemplateMatch& match,
                                                         Span<const Name> goals) noexcept;

} // namespace rocks
