#pragma once

#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AttributeCapture.h>
#include <Abilities/AttributeKey.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilityEffect;
class AttributeMagnitude;
class CallerMagnitude;
class EffectDataReader;
class EffectTagConditions;
class EffectRule;
class CurveRowTemplate;
class ObjectRegistry;
struct AttributeRef;
struct LeveledValue;
struct LeveledValueTemplate;

namespace tags {
class TagDictionary;
struct TagRequirements;
struct TagSet;
} // namespace tags

// 효과 에셋 하나를 실행 값으로 읽으면서 잘못을 모은다(Docs/Design/Abilities 3.6절). 쿠킹 검사와
// 실행 사본 만들기가 같은 규칙을 쓰게 한다. 잘못이 있어도 끝까지 읽어 한 번에 모두 알린다.
class AbilityEffectReader {
public:
    AbilityEffectReader(ObjectRegistry& assets, const ObjectAccessContext& access,
                        const tags::TagDictionary& dictionary, Allocator& allocator,
                        Array<AbilityEffectIssue>& issues) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          issues_(issues), firstIssue_(issues.Size()) {
    }

    // effect를 out에 읽는다. overflow에는 넘침 효과의 객체를 순서대로 더한다(잘못된 칸은 뺀다).
    // name은 채우지 않는다. issues가 늘었으면 out을 쓰지 않는다. 오류: effect를 읽지 못함, 할당
    // 실패.
    Result<void> Read(ObjectHandle effect, AbilityEffectTemplate& out,
                      Array<ObjectHandle>& overflow) noexcept;

private:
    friend class EffectDataReader;

    using Kind = AbilityEffectIssue::Kind;
    using Part = AbilityEffectIssue::Part;

    // 지금 읽는 자리의 잘못이다. 같은 자리의 같은 잘못은 한 번만 넣는다. 만들기 전부터 있던
    // 잘못은 다른 효과의 것이라 견주지 않는다.
    Result<void> Add(Kind kind, const char* problem = nullptr) noexcept;

    // 게임 규칙이 스스로 찾은 잘못이다.
    Result<void> AddRejected(const char* problem) noexcept {
        return Add(Kind::RuleRejected, problem);
    }

    void MoveTo(Part part, usize item = 0) noexcept {
        part_ = part;
        item_ = static_cast<uint32>(item);
    }

    // 하위 객체나 테이블을 빌려 fn에 넘긴다. 읽을 수 없는 객체면 그 자리의 잘못이다.
    template <class T, class Fn>
    Result<void> ReadPart(ObjectHandle handle, Fn&& fn) noexcept;

    // 하위 객체의 실제 타입을 out에 적는다. Base에서 파생해야 한다. 읽을 수 없으면 그 자리의
    // 잘못이고 out은 그대로다.
    template <class Base>
    Result<void> ReadType(ObjectHandle handle, TypeId& out) noexcept;

    Result<void> ReadValues(const AbilityEffect& effect, ObjectHandle self,
                            AbilityEffectTemplate& out, Array<ObjectHandle>& overflow) noexcept;
    Result<void> ReadDuration(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    // 기간 하나를 읽고 하한을 본다. 읽다가 잘못을 찾았으면 그 값은 뜻이 없으므로 하한은 보지
    // 않는다.
    Result<void> ReadTime(ObjectHandle handle, Array<AttributeCapture>& captures,
                          Optional<EffectMagnitudeTemplate>& out) noexcept;
    Result<void> ReadPeriod(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadStacking(const AbilityEffect& effect, ObjectHandle self,
                              AbilityEffectTemplate& out, Array<ObjectHandle>& overflow) noexcept;
    Result<void> ReadModifier(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadCue(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;

    Result<void> ReadRules(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadRule(ObjectHandle handle, TypeId type, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadTagConditions(const EffectTagConditions& source,
                                   AbilityEffectTemplate& out) noexcept;
    Result<void> ReadCondition(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadGameRule(const EffectRule& source, AbilityEffectTemplate& out) noexcept;

    Result<void> ReadMagnitude(ObjectHandle handle, Array<AttributeCapture>& captures,
                               EffectMagnitudeTemplate& out) noexcept;
    Result<void> ReadAttributeMagnitude(const AttributeMagnitude& source,
                                        Array<AttributeCapture>& captures,
                                        EffectMagnitudeTemplate& out) noexcept;
    Result<void> ReadCallerMagnitude(const CallerMagnitude& source,
                                     EffectMagnitudeTemplate& out) noexcept;

    Result<void> ReadLeveled(const LeveledValue& source, LeveledValueTemplate& out) noexcept;
    // table과 row가 모두 비면 커브가 없다. 하나만 비면 잘못이다.
    Result<void> ReadCurve(ObjectHandle table, Name row,
                           SharedPtr<const CurveRowTemplate>& out) noexcept;
    Result<void> ReadAttribute(const AttributeRef& source, AttributeKey& out) noexcept;
    Result<void> ReadTags(const tags::TagSet& source, tags::TagIdSet& out) noexcept;
    Result<void> ReadRequirements(const tags::TagRequirements& source,
                                  tags::ResolvedTagRequirements& out) noexcept;
    Result<void> CheckFinite(float value) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    Array<AbilityEffectIssue>& issues_;
    // 이 읽기가 넣은 첫 잘못의 자리다.
    usize firstIssue_;
    Part part_ = Part::Effect;
    uint32 item_ = 0;
};

} // namespace rocks
