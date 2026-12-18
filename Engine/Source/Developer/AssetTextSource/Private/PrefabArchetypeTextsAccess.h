#pragma once

#include <AssetTextSource/PrefabArchetypeTexts.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Prefab/PrefabArchetype.h>

// PrefabArchetypeTexts(빼기 키)와 GatherPrefabOverrideTexts가 함께 쓰는 모듈 안 부품이다
// (Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d2).
namespace rocks {

class NamePool;
class TypeRegistry;

namespace detail {

// 문구 (id, 원문) 쌍의 키 글자다(`<id 길이>:<id><원문>` — 경계가 모호하지 않다). 오류: 할당 실패.
Result<String> PrefabTextPairKey(const TextSyncText& text) noexcept;

// 편집기 구성의 평범한(층 아닌) 원형인지다(펼치기의 기준·빼기 키의 원형 계약).
bool PlainEditorPrefabArchetype(const PrefabArchetype& archetype) noexcept;

// 원형 하나를 임시 Registry에 올려 노드 글자 없이 root마다 모아 out 뒤에 붙인다(빼기 키의
// 재료 — asset·file은 자리 값이다). 입력 검사 없음. PrefabOverrideTextGather.cpp에 있다(원형
// 올리기 길을 함께 쓴다).
Result<void> GatherPrefabArchetypeKeyTexts(TypeRegistry& types, NamePool& names,
                                           const PrefabArchetype& archetype,
                                           AssetTextGatherResult& out) noexcept;

// PrefabArchetypeTexts를 채우고 읽는 모듈 안 길이다(공개 API는 GatherPrefabArchetypeTexts뿐).
struct PrefabArchetypeTextsAccess {
    // 원형에서 모은 결과로 새 키를 지어 out에 옮긴다(실패하면 out은 그대로).
    static Result<void> Fill(const SharedPtr<const PrefabArchetype>& archetype,
                             const AssetTextGatherResult& gathered,
                             PrefabArchetypeTexts& out) noexcept;

    // PrefabTextPairKey로 지은 키 글자가 테이블에 있는지다(문구마다 키를 한 번 지어 여러 테이블을
    // 본다).
    static bool ContainsPair(const PrefabArchetypeTexts& keys, StringView pairKey) noexcept {
        return keys.pairs_.Contains(pairKey);
    }
};

} // namespace detail

} // namespace rocks
