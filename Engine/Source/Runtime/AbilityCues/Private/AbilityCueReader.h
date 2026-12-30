#pragma once

#include <AbilityCues/AbilityCueIssue.h>
#include <AbilityCues/AbilityCueList.h>
#include <AbilityCues/AbilityCueTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

class AbilityCue;
class CueDataReader;
class CueElement;
class ObjectRegistry;
struct CueActorSettings;
struct CueCondition;
struct CuePlacement;

namespace tags {
class TagDictionary;
} // namespace tags

// 연출 에셋 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 8.4절). 잘못이 있어도
// 끝까지 읽어 한 번에 모두 알린다.
class AbilityCueReader {
public:
    AbilityCueReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                     const tags::TagDictionary& dictionary, Allocator& allocator,
                     Array<AbilityCueIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          issues_(issues) {
    }

    // cue를 out에 읽는다. issues가 늘었으면 out을 쓰지 않는다. 오류: cue를 읽지 못함, 할당 실패.
    Result<void> Read(ObjectHandle cue, AbilityCueTemplate& out) noexcept;

private:
    friend class CueDataReader;

    using Kind = AbilityCueIssue::Kind;

    // 지금 읽는 칸의 잘못이다.
    Result<void> Add(Kind kind, const char* problem = nullptr) noexcept;

    Result<void> ReadActor(const CueActorSettings& source, CueActorSettings& out) noexcept;
    Result<void> ReadList(AbilityCueList list, const ObjectRefArray<CueElement>& source,
                          Array<CueElementTemplate>& out) noexcept;
    Result<void> ReadElement(ObjectHandle element, CueElementTemplate& out) noexcept;
    Result<void> ReadCondition(const CueCondition& source, CueConditionTemplate& out) noexcept;
    Result<void> ReadSurfaces(const Array<uint8>& source, uint64& out) noexcept;
    Result<void> ReadPlacement(const CuePlacement& source, CuePlacementTemplate& out) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    Array<AbilityCueIssue>& issues_;
    // 지금 읽는 자리다.
    Optional<AbilityCueList> list_{};
    uint32 element_ = 0;
};

} // namespace rocks
