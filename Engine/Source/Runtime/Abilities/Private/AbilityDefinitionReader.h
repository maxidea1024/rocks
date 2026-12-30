#pragma once

#include <Abilities/AbilityDefinitionIssue.h>
#include <Abilities/AbilityDefinitionTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AbilityDefinition;
struct AbilityEffectTemplate;
class ObjectRegistry;

namespace tags {
class TagDictionary;
struct TagRequirements;
struct TagSet;
} // namespace tags

// 능력 정의 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 6.1절). 쿠킹 검사와
// 실행 사본 만들기가 같은 규칙을 쓰게 한다. 잘못이 있어도 끝까지 읽는다.
class AbilityDefinitionReader {
public:
    AbilityDefinitionReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                            const tags::TagDictionary& dictionary, Allocator& allocator,
                            Array<AbilityDefinitionIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          issues_(issues), linked_(allocator) {
    }

    // out의 이름은 채우지 않는다. 가리키는 효과 자신의 잘못은 보지 않는다. issues가 늘었으면 out을
    // 쓰지 않는다. 한 번만 부른다. 오류: definition을 읽지 못함, 할당 실패.
    Result<void> Read(ObjectHandle definition, AbilityDefinitionTemplate& out) noexcept;

    // 가리키는 효과들이다. out의 효과 번호는 이 안의 자리다.
    Span<const ObjectHandle> Linked() const noexcept {
        return linked_.View();
    }

private:
    using Kind = AbilityDefinitionIssue::Kind;
    using Part = AbilityDefinitionIssue::Part;

    Result<void> Add(Kind kind, Part part, uint32 item = 0) noexcept;
    Result<void> ReadBehavior(const AbilityDefinition& source,
                              AbilityDefinitionTemplate& out) noexcept;
    Result<void> CheckParameters(const AbilityDefinition& source, const TypeLease& type) noexcept;
    Result<void> ReadTags(const tags::TagSet& source, Part part, tags::TagIdSet& out) noexcept;
    Result<void> ReadRequirements(const tags::TagRequirements& source, Part part,
                                  tags::ResolvedTagRequirements& out) noexcept;
    // out의 ownedTags를 읽은 뒤에 부른다.
    Result<void> ReadTriggers(const AbilityDefinition& source,
                              AbilityDefinitionTemplate& out) noexcept;

    Result<void> ReadEffects(const AbilityDefinition& source,
                             AbilityDefinitionTemplate& out) noexcept;
    Result<void> ReadCost(const AbilityDefinition& source, AbilityDefinitionTemplate& out) noexcept;
    Result<void> ReadCooldown(const AbilityDefinition& source,
                              AbilityDefinitionTemplate& out) noexcept;
    // effect를 out에 읽고 Linked에 더한다. 반환: Linked 안의 자리다. 쓰지 못하는 효과면 잘못을
    // 더하고 비었다. 효과 자신의 잘못은 그 효과의 검사가 알린다.
    Result<Optional<uint32>> ReadEffect(ObjectHandle effect, Part part, uint32 item,
                                        AbilityEffectTemplate& out) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    Array<AbilityDefinitionIssue>& issues_;
    Array<ObjectHandle> linked_;
};

} // namespace rocks
