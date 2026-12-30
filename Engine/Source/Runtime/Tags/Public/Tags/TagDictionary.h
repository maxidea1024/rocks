#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Tags/TagId.h>

namespace rocks {
class StringBuilderBase;
} // namespace rocks

namespace rocks::tags {

class TagDictionaryBuilder;

// redirect 하나다(TagDictionary::RedirectAt — Sparks 리터럴 사전 내보내기 등).
struct TagRedirectEntry {
    StringView from; // 옛 이름(사전이 살아 있는 동안 유효)
    TagId to;        // 최종 대상(빌드가 사슬을 풀었다)
};

// 빌드한 계층 태그 사전이다(Docs/Design/TagDictionary.ko.md 4절, UE UGameplayTagsManager의 태그
// 표 대응). TagDictionaryBuilder::TryBuild가 채우고, 그 뒤에는 바뀌지 않는다. 읽기 전용이라 여러
// 스레드가 잠금 없이 함께 읽는다.
//
// 사용 예:
//   const TagId boss = dictionary.Find("Character.Enemy.Boss");
//   const TagId enemy = dictionary.Find("Character.Enemy");
//   dictionary.Matches(boss, enemy);   // true — boss는 enemy의 하위 태그
//   dictionary.Matches(enemy, boss);   // false
//
// 계약: TagId 인자는 0(없음)이거나 이 사전의 번호다. 범위 밖 번호는 Fatal이다(다른 사전의 번호를
// 섞은 계약 위반). 이 사전을 가리키는 TagIdSet·NativeTag 결합보다 오래 살아야 한다.
class ROCKS_TAGS_API TagDictionary {
public:
    // 빈 사전을 만든다(태그 0개). 저장소는 allocator에서 얻는다.
    explicit TagDictionary(Allocator& allocator) noexcept;
    TagDictionary(TagDictionary&&) noexcept = default;
    TagDictionary& operator=(TagDictionary&&) noexcept = default;
    TagDictionary(const TagDictionary&) = delete;
    TagDictionary& operator=(const TagDictionary&) = delete;
    ~TagDictionary() = default;

    // 태그 수다(자동 부모 포함). 번호는 1..Count()다.
    uint32 Count() const noexcept {
        return static_cast<uint32>(nodes_.Size());
    }

    // tag가 이 사전의 번호(1..Count())인지다.
    bool Contains(TagId tag) const noexcept {
        return tag.value != 0 && tag.value <= nodes_.Size();
    }

    // 이름의 번호다. 사전에 없으면 redirect(옛 이름 → 새 이름)를 따르고, 그래도 없으면 0이다.
    TagId Find(StringView name) const noexcept;

    // 안정 id의 번호다. 없거나 빈 Guid면 0이다.
    TagId FindById(const Guid& id) const noexcept;

    // 태그 이름이다(사전이 살아 있는 동안 유효). tag는 Contains여야 한다.
    StringView Name(TagId tag) const noexcept;

    // 안정 id다(저장 값 — 6절). tag는 Contains여야 한다.
    Guid IdOf(TagId tag) const noexcept;

    // 부모 태그다. 최상위 태그면 0이다. tag는 Contains여야 한다.
    TagId Parent(TagId tag) const noexcept;

    // 마디 수다(최상위 1). tag는 Contains여야 한다.
    uint32 Depth(TagId tag) const noexcept;

    // 원천이 선언한 태그인지다(false면 하위 태그 때문에 생긴 자동 부모다). tag는 Contains여야 한다.
    bool IsExplicit(TagId tag) const noexcept;

    // tag가 parentOrSelf와 같거나 그 하위 태그인지다(UE FGameplayTag::MatchesTag). 둘 중 하나가
    // 0이면 false다. 상수 시간이다.
    bool Matches(TagId tag, TagId parentOrSelf) const noexcept;

    // 같은 태그인지다(UE MatchesTagExact). 0끼리는 false다.
    static constexpr bool MatchesExact(TagId tag, TagId other) noexcept {
        return tag.IsValid() && tag == other;
    }

    // redirect 수다.
    uint32 RedirectCount() const noexcept {
        return static_cast<uint32>(redirects_.Size());
    }

    // index번째 redirect다(0..RedirectCount()-1, 옛 이름 byte 순 — ScriptRuntime 24장 28.6절
    // h2-D1). 범위 밖이면 Fatal이다.
    //
    // 사용 예:
    //   for (uint32 at = 0; at < dictionary.RedirectCount(); ++at) {
    //       const TagRedirectEntry redirect = dictionary.RedirectAt(at);
    //       Write(redirect.from, dictionary.Name(redirect.to));
    //   }
    TagRedirectEntry RedirectAt(uint32 index) const noexcept;

    // 사전 내용(이름·id·redirect) 해시다. 같은 내용이면 같은 값이다(네트워크 색인 대조 —
    // 3절). 빈 사전도 정해진 값을 갖는다(빌드한 사전만 — 직접 만든 빈 사전은 0).
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

    // 진단용 표기를 붙인다: 태그 이름, 0이면 `<no tag>`, 범위 밖이면 `<unknown tag #n>`.
    // 오류: out의 할당 실패.
    Result<void> Describe(TagId tag, StringBuilderBase& out) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 원천의 comment다(없으면 빈 문자열 — 편집용). tag는 Contains여야 한다.
    StringView Comment(TagId tag) const noexcept;
#endif

private:
    friend class TagDictionaryBuilder;

    struct Node {
        uint32 nameOffset = 0;
        uint32 nameBytes = 0;
        Guid id;
        uint32 parent = 0; // TagId 값, 0은 최상위
        uint32 subtreeEnd =
            0; // 하위 태그 구간 끝(0부터 센 node 위치, 제외) — 하위는 바로 뒤에 붙어 있다
        uint16 depth = 0;
        bool isExplicit = false;
#if ROCKS_WITH_EDITOR_DATA
        uint32 commentOffset = 0;
        uint32 commentBytes = 0;
#endif
    };

    struct Redirect {
        uint32 nameOffset = 0;
        uint32 nameBytes = 0;
        uint32 target = 0; // TagId 값
    };

    const Node& NodeAt(TagId tag) const noexcept;
    StringView TextAt(uint32 offset, uint32 bytes) const noexcept;
    usize FindNodeIndex(StringView name) const noexcept;

    Array<Node> nodes_;         // 이름 순
    Array<uint32> nodesById_;   // node 위치, 안정 id 순
    Array<Redirect> redirects_; // 옛 이름 순
    String text_;               // 이름·comment 글자
    ContentHash hash_;
};

} // namespace rocks::tags
