#pragma once

#include <Abilities/TagEffectIssue.h>
#include <Abilities/TagEffectTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>
#include <Tags/Tag.h>

namespace rocks {

class AbilityEffect;
class ObjectRegistry;
class TagEffectEntry;

namespace tags {
class TagDictionary;
} // namespace tags

// 태그 효과 테이블 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 5.7절). 쿠킹
// 검사와 실행 사본 만들기가 같은 규칙을 쓰게 한다. 잘못이 있어도 끝까지 읽는다.
class TagEffectTableReader {
public:
    TagEffectTableReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                         const tags::TagDictionary& dictionary, Allocator& allocator,
                         Array<TagEffectIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          issues_(issues), linked_(allocator) {
    }

    // table의 항목을 out 끝에 더한다. 한 번만 부른다. 항목이 효과를 가리키는 번호는 Linked() 안의
    // 자리다. issues가 늘었으면 out을 쓰지 않는다. 오류: table을 읽지 못함, 할당 실패.
    Result<void> Read(ObjectHandle table, Array<TagEffectTemplate>& out) noexcept;

    // 읽은 테이블의 에셋 id다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    // 항목들이 가리키는 효과의 객체다. 겹칠 수 있다.
    Span<const ObjectHandle> Linked() const noexcept {
        return linked_.View();
    }

private:
    using Kind = TagEffectIssue::Kind;

    // 지금 읽는 항목의 잘못이다. 같은 잘못은 한 번만 넣는다.
    Result<void> Add(Kind kind) noexcept;
    Result<void> ReadEntry(const TagEffectEntry& source, TagEffectTemplate& out) noexcept;
    Result<void> ReadSide(const tags::Tag& tag, uint32 countLimit,
                          const ObjectRefArray<AbilityEffect>& effects,
                          TagEffectTemplate::Side& out) noexcept;
    // 효과 하나를 entry의 out에 더한다. entry의 두 태그는 이미 읽었다.
    Result<void> ReadEffect(ObjectHandle effect, const TagEffectTemplate& entry,
                            TagEffectTemplate::Side& out) noexcept;
    Result<void> ReadEffects(const ObjectRefArray<AbilityEffect>& effects,
                             const TagEffectTemplate& entry, TagEffectTemplate::Side& out) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    Array<TagEffectIssue>& issues_;
    Array<ObjectHandle> linked_;
    AssetId asset_{};
    uint32 entry_ = 0;
    // 지금 읽는 항목의 첫 잘못이 들어갈 자리다.
    usize firstIssue_ = 0;
};

} // namespace rocks
