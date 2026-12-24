#pragma once

#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AttributeCapture.h>
#include <Abilities/AttributeKey.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilityEffect;
class AttributeMagnitude;
class CalculatedMagnitude;
class CallerMagnitude;
class EffectAbilityGrant;
class EffectBlockAbilities;
class EffectCancelAbilities;
class EffectDataReader;
class EffectExecutionEntry;
class EffectAdditional;
class EffectGrantAbilities;
class EffectImmunity;
class EffectLink;
class EffectRemoveOther;
class EffectTagConditions;
class EffectRule;
class CurveRowTemplate;
class ObjectRegistry;
struct AbilityEffectQuery;
struct AttributeRef;
struct EffectQuery;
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
          issues_(issues), firstIssue_(issues.Size()), linked_(allocator),
          linkedAbilities_(allocator) {
    }

    // effect를 out에 읽는다. 한 번만 부른다. name은 채우지 않는다. out이 다른 효과를 가리키는
    // 번호는 Linked() 안의 자리다. issues가 늘었으면 out을 쓰지 않는다. 오류: effect를 읽지 못함,
    // 할당 실패.
    Result<void> Read(ObjectHandle effect, AbilityEffectTemplate& out) noexcept;

    // 읽은 효과가 가리키는 다른 효과의 객체다. 겹칠 수 있다.
    Span<const ObjectHandle> Linked() const noexcept {
        return linked_.View();
    }

    // 읽은 효과가 주는 능력 정의의 객체다. out의 능력 번호는 이 안의 자리다.
    Span<const ObjectHandle> LinkedAbilities() const noexcept {
        return linkedAbilities_.View();
    }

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

    Result<void> ReadValues(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadDuration(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    // 기간 하나를 읽고 하한을 본다. 읽다가 잘못을 찾았으면 그 값은 뜻이 없으므로 하한은 보지
    // 않는다.
    Result<void> ReadTime(ObjectHandle handle, AbilityEffectTemplate& effect,
                          Optional<EffectMagnitudeTemplate>& out) noexcept;
    Result<void> ReadPeriod(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadStacking(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadModifier(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;
    // Source는 EffectModifier나 EffectCaptureModifier다.
    template <class Source>
    Result<void> ReadModifierValues(const Source& source, AbilityEffectTemplate& effect,
                                    EffectModifierTemplate& out) noexcept;
    Result<void> ReadExecution(const EffectExecutionEntry& source,
                               AbilityEffectTemplate& out) noexcept;
    // 실행 계산의 실행 객체를 만들고, 그것이 읽겠다고 말한 수치의 번호를 captured에 모은다.
    Result<void> ReadExecutionCalculation(ObjectHandle handle, AbilityEffectTemplate& effect,
                                          EffectExecutionTemplate& out,
                                          Array<uint32>& captured) noexcept;
    // captured가 null이면 계산이 읽는 수치를 모르는 것이다. 그때는 견주지 않는다.
    Result<void> ReadCaptureModifier(ObjectHandle handle, const Array<uint32>* captured,
                                     AbilityEffectTemplate& effect,
                                     EffectExecutionTemplate& out) noexcept;
    Result<void> ReadCue(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;

    Result<void> ReadRules(const AbilityEffect& effect, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadRule(ObjectHandle handle, TypeId type, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadTagConditions(const EffectTagConditions& source,
                                   AbilityEffectTemplate& out) noexcept;
    Result<void> ReadImmunity(const EffectImmunity& source, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadRemoveOther(const EffectRemoveOther& source,
                                 AbilityEffectTemplate& out) noexcept;
    Result<void> ReadAdditional(const EffectAdditional& source,
                                AbilityEffectTemplate& out) noexcept;
    Result<void> ReadGrantAbilities(const EffectGrantAbilities& source,
                                    AbilityEffectTemplate& out) noexcept;
    Result<void> ReadGrantedAbility(const EffectAbilityGrant& source,
                                    AbilityEffectTemplate& out) noexcept;
    Result<void> ReadBlockAbilities(const EffectBlockAbilities& source,
                                    AbilityEffectTemplate& out) noexcept;
    Result<void> ReadCancelAbilities(const EffectCancelAbilities& source,
                                     AbilityEffectTemplate& out) noexcept;
    // always면 조건 없이 거는 항목이다. 그런 항목이 자기 자신을 가리키면 잘못이다.
    Result<void> ReadLink(ObjectHandle handle, bool always, const AbilityEffectTemplate& effect,
                          Array<EffectLinkTemplate>& out) noexcept;
    Result<void> ReadCondition(ObjectHandle handle, AbilityEffectTemplate& out) noexcept;
    Result<void> ReadGameRule(const EffectRule& source, AbilityEffectTemplate& out) noexcept;

    // 읽는 수치는 effect의 captures에 더한다.
    Result<void> ReadMagnitude(ObjectHandle handle, AbilityEffectTemplate& effect,
                               EffectMagnitudeTemplate& out) noexcept;
    Result<void> ReadAttributeMagnitude(const AttributeMagnitude& source,
                                        AbilityEffectTemplate& effect,
                                        EffectMagnitudeTemplate& out) noexcept;
    Result<void> ReadCalculatedMagnitude(const CalculatedMagnitude& source,
                                         AbilityEffectTemplate& effect,
                                         EffectMagnitudeTemplate& out) noexcept;
    // 효과가 capture를 읽게 하고 captures 안의 번호를 out에 적는다. 이미 읽으면 그 번호다.
    Result<void> AddCapture(const AttributeCapture& capture, AbilityEffectTemplate& effect,
                            uint32& out) noexcept;
    Result<void> ReadCallerMagnitude(const CallerMagnitude& source,
                                     EffectMagnitudeTemplate& out) noexcept;

    Result<void> ReadLeveled(const LeveledValue& source, LeveledValueTemplate& out) noexcept;
    // 다른 효과를 가리키는 칸이다. linked_에 더하고 그 자리를 out 끝에 적는다. 대표 에셋이 아니거나
    // 읽을 수 없으면 그 자리의 잘못이다.
    Result<void> ReadLinked(ObjectHandle effect, Array<uint32>& out) noexcept;
    Result<void> ReadLinkedList(const ObjectRefArray<AbilityEffect>& source,
                                Array<uint32>& out) noexcept;
    Result<void> ReadQueries(const Array<EffectQuery>& source,
                             Array<AbilityEffectQuery>& out) noexcept;
    Result<void> ReadQuery(const EffectQuery& source, AbilityEffectQuery& out) noexcept;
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
    // 읽는 효과다.
    ObjectHandle self_{};
    Array<ObjectHandle> linked_;
    Array<ObjectHandle> linkedAbilities_;
    // 다음 항목에 줄 EffectLinkTemplate::number다.
    uint32 nextLink_ = 0;
};

} // namespace rocks
