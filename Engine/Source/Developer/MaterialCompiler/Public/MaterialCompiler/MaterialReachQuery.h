#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialReachedNode.h>
#include <MaterialCompiler/MaterialTranslationInput.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>

// 저장 전 그래프의 자리 노드 도달 판정이다(Docs/Design/MaterialSystem 5.4절 V12 개정 65 — Unreal
// 교환 UXR14 b·c).
namespace rocks::material {

// input 그래프에서 카탈로그에 없는 노드(자리 노드 — NodeGraph GD14)가 targets의 번역 대상 가운데
// 하나라도에서 정적 해석·DCE 뒤 결과에 닿는지 보고, 닿는 노드를 out에 (asset, graph, node) 순 중복
// 없이 담는다(out의 이전 내용은 지운다). 펼친 함수·MaterialSample 안의 자리 노드는 그 원본 문서의
// 위치다. 대상마다 input을 그 target으로 번역하되(input.allStaticBranches를 이 함수가 켠다) static
// 선택은 고르지 않은 쪽도 닿는 것으로 본다: StaticSwitch·StaticSwitchParameter의 다른 가지와
// StaticSwitch Value 입력의 위쪽, 숨긴 레이어 — 인스턴스가 static 값·레이어 표시를 바꿔 쿠킹하는
// 변형을 포함한다. 대상(형식·품질·기능)이 가르는 스위치는 target이, pass가 가르는 스위치는 번역이
// 조건 분기로 남겨 함께 본다. 위쪽 근사라 실제 변형에서는 닿지 않는 노드도 닿음으로 볼 수 있다
// (판정 번역은 static 값으로 아래쪽을 접지 않는다). 자리 노드는 핀 목록이 없어 간선 핀 키를
// 자유롭게 쓴다.
//
// 사용 예(교환 — 엔진 컴파일 프로필의 형식마다 MaterialCook MakeMaterialCookTarget):
//   Array<MaterialReachedNode> reached(allocator);
//   if (auto found = FindReachingUnknownNodes(allocator, input, targets, reached); !found) { ... }
//   if (!reached.IsEmpty()) { /* 결과 2·3번 */ }
//
// 오류: targets가 비면 InvalidArgument, 번역의 시스템 오류(할당 실패, 문서 도메인·출력 노드 없음
// InvalidArgument). 실패하면 out은 빈다. 그래프 오류는 판정에 쓰지 않는다.
ROCKS_MATERIALCOMPILER_API Result<void>
FindReachingUnknownNodes(Allocator& allocator, const MaterialTranslationInput& input,
                         Span<const MaterialTranslationTarget> targets,
                         Array<MaterialReachedNode>& out) noexcept;

} // namespace rocks::material
