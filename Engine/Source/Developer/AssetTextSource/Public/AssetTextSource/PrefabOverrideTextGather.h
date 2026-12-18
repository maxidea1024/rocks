#pragma once

#include <AssetTextSource/PrefabArchetypeTexts.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>

// prefab override 집합에 저장된 에셋 문구를 모은다(Docs/Design/Localization 7.3절 "LZ5c3d2c 구현
// 규칙"). 집합 payload는 스키마 없이 풀 수 없으므로 집합을 그 기준 원형에 펼쳐
// (ExpandPrefabOverrideSet) 임시 Registry에 올려 모으고, 기준 원형·nested 원형에서 모은 것과
// id·원문이 모두 같은 문구를 뺀다 — 남는 것이 집합이 바꾸거나 더한 문구다. id만 같고 원문이 다르면
// 남겨 text-check가 id 충돌로 드러낸다.
//
// 사용 예(레벨 배치 — 공급이 배치 prefab의 편집기 원형을 푼 뒤):
//   PrefabOverrideTextInput input;
//   input.types = &types;
//   input.names = &names;                        // 원형을 만든 공급과 같은 이름 풀
//   input.archetype = archetype;                 // GetPrefabArchetypeById(Editor)의 결과
//   input.set = &placement.overrides;
//   input.nested = nestedArchetypes.View();      // 집합의 NestedInstance 추가 노드 순서
//   input.site = instanceText.View();            // placement.instanceGuid 표준형
//   input.asset = "/Game/Maps/Town 0d6f…";
//   input.file = "C:/Project/Content/Maps/Town.rasset";
//   if (auto done = GatherPrefabOverrideTexts(input, gathered); !done) { /* 그 에셋의 실패 */ }
namespace rocks {

class NamePool;
class TypeRegistry;

// GatherPrefabOverrideTexts의 입력이다. 포인터·글자는 빌리고(부름 동안 살아야 한다) 원형은 부름
// 동안 함께 쥔다.
struct PrefabOverrideTextInput {
    // 원형 본문 타입의 등록부다(null이면 InvalidArgument). 부르는 스레드가 소유 스레드다.
    TypeRegistry* types = nullptr;
    // 펼치기와 임시 Registry의 이름 풀이다 — 원형을 만든 공급과 같은 풀(null이면 InvalidArgument).
    NamePool* names = nullptr;
    // 집합의 기준 원형이다(편집기 구성의 평범한 원형 — null·다른 구성·층 원형(LayeredNested()가
    // 비지 않음)은 InvalidArgument).
    // PrefabAsset.overrides는 base, nested[i].overrides는 nested[i].prefab, 레벨 배치는
    // placement.prefab의 원형이다.
    SharedPtr<const PrefabArchetype> archetype;
    // override 집합이다(null이면 InvalidArgument).
    const PrefabOverrideSet* set = nullptr;
    // 집합의 NestedInstance 추가 노드 순서의 원형이다(ExpandPrefabOverrideSet의 nested 그대로 —
    // 없으면 빈다, null 원소는 InvalidArgument).
    Span<const SharedPtr<const PrefabArchetype>> nested;
    // 집합 자리 글자다(노드 글자 첫 마디 — 비거나 `/`·`|`를 담으면 InvalidArgument). variant 집합은
    // `Variant`, 중첩 집합은 그 NodeGuid 표준형, 레벨 배치는 instanceGuid 표준형이다.
    StringView site;
    // LZ5c3c와 같다(asset·file이 비면 InvalidArgument).
    StringView asset;
    StringView file;
    reflection_text::TextReferenceResolver* resolver = nullptr;
    // 미리 센 빼기 열쇠다(GatherPrefabArchetypeTexts — 빌림). 비면 함수가 기준·nested 원형을 스스로
    // 센다. 주면 기준 원형 하나 다음 nested 원형마다 하나(같은 차례 — 같은 원형이 여러 칸이면 같은
    // 열쇠를 거듭 줘도 된다)이고, 수가 `1 + nested.Size()`가 아니거나 null 원소가 있거나 칸의
    // Archetype()이 그 칸의 원형(archetype·nested[i])과 다르면 InvalidArgument다. 결과는 주든 안
    // 주든 같다.
    Span<const PrefabArchetypeTexts* const> archetypeTexts;
};

// 집합 자리 글자로 쓰는 variant 집합의 이름이다(PrefabAsset.overrides).
inline constexpr StringView PrefabVariantOverrideSite = "Variant";

// input.set이 바꾸거나 더한 에셋 문구·코드 문구 쓰임을 out 뒤에 붙인다(out을 비우지 않는다).
// 자리 글자는 `<노드 글자>/<LZ5c3c 자리 글자>`이고 노드 글자는 펼친 원형 노드의
// `<site>|<경로 Guid>|…|<NodeGuid>`(경로가 비면 `<site>|<NodeGuid>`)다.
//
// 차례: (1) ScanPrefabOverrideTexts에서 문구도 걷지 못한 자리도 없고 추가 Object·선언 subobject
// 노드도 없으면(그 클래스 기본값 문구는 record에 Text가 없어도 생긴다) 펼치지 않고 성공(아무것도
// 붙이지 않는다). (2) ExpandPrefabOverrideSet — 적용하지 못한 항목(편집기 펼치기의
// ResolveIssues — 고아·검토)은 게임에 나오지 않으므로 모으지 않고 Warning 로그 한 줄을 남긴다. (3)
// 기준 원형·nested 원형(같은 원형은 한 번 — input.archetypeTexts를 주면 그 열쇠를 쓰고 올리지
// 않는다)·펼친 원형을 각각 임시 Registry에 PrefabGraphStage로 올려 root마다 모은다(편집 기본값,
// 모르는 형은 건너뛰지 않는다). (4) 펼친 원형 결과에서 기준·nested 결과와 (id, 원문)이 같은 문구와
// 같은 키의 코드 문구 쓰임을 뺀다.
//
// 오류: 입력 위반(archetypeTexts 계약 포함) InvalidArgument(로그 없음 — 부르는 쪽 계약 위반), 집합
// payload 손상 CorruptData, 펼치기의 오류, 원형 올리기의 오류(표의 미등록 형 NotFound 등), 모으기의
// 오류, 할당 실패 OutOfMemory — 입력 위반 밖의 실패는 집합 자리·에셋을 담은 Error 로그 한 줄을
// 남긴다.
// 실패하면 out의 뒤쪽은 정하지 않는다(부르는 쪽은 그 에셋을 실패로 본다).
//
// 스레드: 부르는 스레드가 types와 임시 Registry의 소유 스레드다(다른 Registry의 접근 scope 안에서
// 불러도 된다 — 임시 Registry scope를 스스로 연다).
ROCKS_ASSETTEXTSOURCE_API Result<void>
GatherPrefabOverrideTexts(const PrefabOverrideTextInput& input,
                          AssetTextGatherResult& out) noexcept;

} // namespace rocks
