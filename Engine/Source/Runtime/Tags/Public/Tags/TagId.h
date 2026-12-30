#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 계층 태그의 실행 번호와 이름 규칙이다(Docs/Design/TagDictionary.ko.md 3절).
//
// 태그 이름은 점으로 나눈 마디다(`Character.Enemy.Boss`). 마디는 `[A-Za-z0-9_]` 1자 이상이고
// 대소문자를 가린다. 앞 마디들이 부모다(`Character.Enemy`·`Character`).
//
// TagId는 한 TagDictionary 안의 조밀한 번호다(1부터, 0은 없음). 사전이 이름 순(byte 비교)으로
// 매기므로 같은 사전이면 process·기계가 달라도 같은 번호다. 저장 데이터에는 번호 대신 안정 id
// (Guid — TagDictionary::IdOf)를 쓴다. 다른 사전의 번호와 섞지 않는다.
namespace rocks::tags {

// 태그 이름 전체 byte 상한이다(3절).
inline constexpr usize MaxTagNameBytes = 256;

// 태그 이름 마디 수(깊이) 상한이다(3절).
inline constexpr uint32 MaxTagDepth = 16;

struct TagId {
    uint32 value = 0;

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    friend constexpr bool operator==(TagId, TagId) noexcept = default;

    friend constexpr bool operator<(TagId left, TagId right) noexcept {
        return left.value < right.value;
    }
};

// name이 태그 이름 규칙(3절)을 지키는지다. 어기면 false이고 reason이 null이 아니면 영어 까닭
// (정적 문자열)을 쓴다.
//
// 사용 예:
//   const char* reason = nullptr;
//   if (!IsValidTagName("Damage..Fire", &reason)) { /* reason: "name has an empty segment" */ }
ROCKS_TAGS_API bool IsValidTagName(StringView name, const char** reason = nullptr) noexcept;

// 원천이 id를 적지 않은 태그의 안정 id다: BLAKE3("rocks.tag\0" + name)의 앞 16 byte(high가 앞
// 8 byte, big-endian — 3절). 이름을 바꿀 때 옛 이름의 이 값을 새 항목의 id로 적는다. name은
// 규칙을 지킨다고 가정하지 않는다(그대로 해시한다).
ROCKS_TAGS_API Guid DeriveTagGuid(StringView name) noexcept;

} // namespace rocks::tags
