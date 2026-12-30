#pragma once

#include <Abilities/AbilityKitIssue.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct AbilityKitAbility;
struct AbilityKitEffect;
struct AttributeSetEntry;

namespace tags {
class TagDictionary;
} // namespace tags

// AbilityKit 에셋 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 11.2.1절). 쿠킹
// 검사와 실행 사본 만들기가 같은 규칙을 쓰게 한다. 잘못이 있어도 끝까지 읽는다.
class AbilityKitReader {
public:
    AbilityKitReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                     const tags::TagDictionary& dictionary, Allocator& allocator,
                     Array<AbilityKitIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          issues_(issues), effects_(allocator), abilities_(allocator) {
    }

    // out의 이름은 채우지 않는다. 가리키는 효과와 능력 자신의 잘못은 보지 않는다. issues가 늘었으면
    // out을 쓰지 않는다. 한 번만 부른다. 오류: kit을 읽지 못함, 할당 실패.
    Result<void> Read(ObjectHandle kit, AbilityKitTemplate& out) noexcept;

    // 가리키는 효과들이다. out의 효과 번호는 이 안의 자리다. 겹칠 수 있다.
    Span<const ObjectHandle> LinkedEffects() const noexcept {
        return effects_.View();
    }

    // 가리키는 능력들이다. out의 능력 번호는 이 안의 자리다. 겹칠 수 있다.
    Span<const ObjectHandle> LinkedAbilities() const noexcept {
        return abilities_.View();
    }

private:
    using Kind = AbilityKitIssue::Kind;
    using Part = AbilityKitIssue::Part;

    // 지금 읽는 항목의 잘못이다.
    Result<void> Add(Kind kind) noexcept {
        return issues_.TryPushBack(AbilityKitIssue{kind, part_, item_});
    }

    Result<void> ReadSet(const AttributeSetEntry& source, AbilityKitTemplate& out) noexcept;
    Result<void> ReadEffect(const AbilityKitEffect& source, AbilityKitTemplate& out) noexcept;
    Result<void> ReadAbility(const AbilityKitAbility& source, AbilityKitTemplate& out) noexcept;
    // asset이 T인 대표 에셋이면 linked에 더한다. 반환: linked 안의 자리다. 쓰지 못하는 것이면
    // 잘못을 더하고 비었다. 오류: 할당 실패.
    template <class T>
    Result<Optional<uint32>> Link(ObjectHandle asset, Kind unreadable,
                                  Array<ObjectHandle>& linked) noexcept;
    Result<void> CheckLevel(float level) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    Array<AbilityKitIssue>& issues_;
    Array<ObjectHandle> effects_;
    Array<ObjectHandle> abilities_;
    Part part_ = Part::AttributeSet;
    uint32 item_ = 0;
};

} // namespace rocks
