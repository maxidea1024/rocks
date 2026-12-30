#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialUnrealClassStatus.h>

// UE 머티리얼 식 클래스 → Rocks 노드 종류 실행 표다(Docs/Design/MaterialSystem 19.2.2절 (c),
// UnrealExchange 요구 UXR12). 단일 원본 MaterialNodeCatalog.json의 (unrealClass, node, status)를
// 정적 표로 담는다 — 시험 MaterialSchema_UnrealClassTableMatchesCatalogFile가 목록 파일과 대조한다.
// 번역할 수 있는지(그 노드 종류가 스키마에 등록되었는지)는 부른 쪽이 MaterialNodeCatalog::Find로
// 본다(플러그인 노드는 플러그인이 등록했을 때만 있다).
//
// 임포터 규칙: CommonGraph인데 node가 비었으면(Comment) 노드를 만들지 않고 layout 주석으로 옮긴다.
// Composite는 Graph.Collapsed(하위 그래프)이고, 그 안의 PinBase는 하위 그래프 경계 노드다 — 표의
// node는 Graph.Input이고 UE PinDirection이 EGPD_Input이면 Graph.Output으로 바꾼다
// (EGPD_Output은 출력 핀만 가진 입력 경계다 — UE GetOutputs·GetCaption "Input").
//
// 사용 예(교환 — 내보낸 class "MaterialExpressionAdd" 앞에 U를 붙인다):
// clang-format off
//   const MaterialUnrealClassEntry* entry = FindMaterialNodeForUnrealClass("UMaterialExpressionAdd");
//   if (entry != nullptr && !entry->node.IsEmpty()) {
//       // entry->node == "Material.Add"
//   }
// clang-format on
//
// 스레드: 정적 상수 표라 어느 스레드에서나 읽는다. 수명: 문자열은 프로그램 끝까지 유효하다.
namespace rocks::material {

struct MaterialUnrealClassEntry {
    // UE 클래스 이름이다(UMaterialExpression<X>, 옛 클래스는 UDEPRECATED_<X>).
    StringView unrealClass;
    // Rocks 노드 종류 이름이다(Material.*·Graph.*·플러그인 접두). Abstract·Excluded·Comment는
    // 비어 있다.
    StringView node;
    MaterialUnrealClassStatus status = MaterialUnrealClassStatus::Excluded;
};

// 표 전체다(unrealClass byte 순 — 엄격 오름차순, 목록 파일 행 수와 같다). 오류 없음. 수명: 정적
// 표라 프로그램 끝까지 유효하다. 예: for (const MaterialUnrealClassEntry& entry :
// MaterialUnrealClassEntries()) { ... }
ROCKS_MATERIALSCHEMA_API Span<const MaterialUnrealClassEntry> MaterialUnrealClassEntries() noexcept;

// unrealClass(대소문자 구분 — 목록 파일 키 그대로, U 접두 필요)의 항목이다. 목록에 없으면 nullptr
// 이다(부른 쪽이 "번역 못 한 노드"로 다룬다). 수명: 돌려준 항목은 정적 표 안이다.
ROCKS_MATERIALSCHEMA_API const MaterialUnrealClassEntry*
FindMaterialNodeForUnrealClass(StringView unrealClass) noexcept;

} // namespace rocks::material
