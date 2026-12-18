#pragma once

#include <Core/Containers/HashSet.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Prefab/PrefabArchetype.h>

// prefab 원형 하나의 문구 빼기 키다(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d2).
namespace rocks {

class NamePool;
class TypeRegistry;

namespace detail {
struct PrefabArchetypeTextsAccess;
} // namespace detail

// 원형 하나에서 모은 문구의 빼기 키다: (id, 원문) 쌍과 코드 문구 키 테이블, 그리고 센 원형. 같은
// prefab 배치가 많은 레벨에서 공급이 원형마다 한 번 세어 GatherPrefabOverrideTexts의
// archetypeTexts로 넘긴다(집합마다 기준 원형을 다시 올리지 않는다). GatherPrefabArchetypeTexts만
// 채운다.
//
// 사용 예:
//   PrefabArchetypeTexts keys;
//   if (auto made = GatherPrefabArchetypeTexts(types, names, archetype, keys); !made) { … }
//   const PrefabArchetypeTexts* row[] = {&keys};
//   input.archetypeTexts = Span<const PrefabArchetypeTexts* const>(row);
//
// 수명: 이동 전용이다. 센 원형을 함께 쥐고(원형 lease가 types를 가리킨다 — types를 닫기 전에
// 버린다), 테이블은 모듈 allocator 위에 있다. 스레드: 한 스레드에서 쓴다(읽기는 여러 스레드 가능).
class PrefabArchetypeTexts {
public:
    // 빈 키다(센 원형 없음 — Archetype()이 null).
    ROCKS_ASSETTEXTSOURCE_API PrefabArchetypeTexts() noexcept;
    PrefabArchetypeTexts(const PrefabArchetypeTexts&) = delete;
    PrefabArchetypeTexts& operator=(const PrefabArchetypeTexts&) = delete;
    PrefabArchetypeTexts(PrefabArchetypeTexts&&) noexcept = default;
    PrefabArchetypeTexts& operator=(PrefabArchetypeTexts&&) noexcept = default;
    ~PrefabArchetypeTexts() = default;

    // 센 원형이다(아직 세지 않았으면 null). archetypeTexts 칸이 같은 칸의 원형과 맞는지 본다.
    const PrefabArchetype* Archetype() const noexcept {
        return archetype_.Get();
    }

    // 서로 다른 (id, 원문) 쌍의 수다.
    usize TextCount() const noexcept {
        return pairs_.Count();
    }

    // 서로 다른 코드 문구 키의 수다.
    usize CodeTextCount() const noexcept {
        return codeKeys_.Count();
    }

    // text와 id·원문이 모두 같은 문구가 원형에 있는지다(자리·asset·file은 보지 않는다).
    // 오류: 키 글자 할당 실패 OutOfMemory.
    ROCKS_ASSETTEXTSOURCE_API Result<bool> Covers(const TextSyncText& text) const noexcept;

    // 같은 키의 코드 문구 쓰임이 원형에 있는지다.
    bool CoversCode(StringView key) const noexcept {
        return codeKeys_.Contains(key);
    }

private:
    friend struct detail::PrefabArchetypeTextsAccess;

    SharedPtr<const PrefabArchetype> archetype_;
    HashSet<String> pairs_;
    HashSet<String> codeKeys_;
};

// archetype을 임시 Registry에 올려(PrefabGraphStage — 편집 기본값, 모르는 형은 건너뛰지 않는다)
// root마다 문구를 모아 그 빼기 키를 out에 채운다(out의 앞 내용은 버린다).
// GatherPrefabOverrideTexts가 스스로 셀 때와 같은 길이다. 노드 0개 원형은 테이블이 빈 키다
// (Archetype()은 그 원형 — archetypeTexts에 그대로 줄 수 있다).
//
// 인자: types·names — 원형을 만든 공급과 같은 등록부·이름 풀(GatherPrefabOverrideTexts와 같다).
//
// 오류: archetype null·편집기 구성이 아님·층 원형(LayeredNested()가 비지 않음) InvalidArgument(로그
// 없음), 원형 올리기의 오류(테이블의 미등록 형 NotFound 등)·모으기·할당 실패는 그 오류다(로그 없음
// — 부르는 쪽이 에셋 문맥과 함께 남긴다). 실패하면 out은 빈 키다.
//
// 스레드: 부르는 스레드가 types와 임시 Registry의 소유 스레드다(임시 Registry scope를 스스로 연다).
ROCKS_ASSETTEXTSOURCE_API Result<void>
GatherPrefabArchetypeTexts(TypeRegistry& types, NamePool& names,
                           SharedPtr<const PrefabArchetype> archetype,
                           PrefabArchetypeTexts& out) noexcept;

} // namespace rocks
