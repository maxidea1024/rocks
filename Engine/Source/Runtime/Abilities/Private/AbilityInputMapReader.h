#pragma once

#include <Abilities/AbilityInputIssue.h>
#include <Abilities/AbilityInputTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct AbilityInputEntry;

namespace tags {
class TagDictionary;
} // namespace tags

// 능력 입력 표 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 6.7절). 쿠킹 검사와
// 실행 사본 만들기가 같은 규칙을 쓰게 한다. 잘못이 있어도 끝까지 읽는다.
class AbilityInputMapReader {
public:
    AbilityInputMapReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                          const tags::TagDictionary& dictionary,
                          Array<AbilityInputIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), issues_(issues) {
    }

    // map의 액션을 확인, 취소, 항목의 순서로 out에 더한다. out은 비어 있어야 한다. issues가
    // 늘었으면 out을 쓰지 않는다. 오류: map을 읽지 못함, 할당 실패.
    Result<void> Read(ObjectHandle map, Array<AbilityInputTemplate>& out) noexcept;

    // 읽은 표의 에셋 id다.
    AssetId Asset() const noexcept {
        return asset_;
    }

private:
    using Kind = AbilityInputIssue::Kind;

    // 지금 읽는 칸의 잘못이다.
    Result<void> Add(Kind kind) noexcept {
        return issues_.TryPushBack(AbilityInputIssue{kind, entry_, use_});
    }

    // 확인이나 취소의 액션이다. 비었으면 아무것도 더하지 않는다.
    Result<void> ReadAnswer(ObjectHandle action, AbilityInputUse use,
                            Array<AbilityInputTemplate>& out) noexcept;
    Result<void> ReadEntry(const AbilityInputEntry& source,
                           Array<AbilityInputTemplate>& out) noexcept;
    Result<void> ReadAction(ObjectHandle action, AbilityInputTemplate& out) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Array<AbilityInputIssue>& issues_;
    AssetId asset_{};
    uint32 entry_ = 0;
    AbilityInputUse use_ = AbilityInputUse::Ability;
};

} // namespace rocks
