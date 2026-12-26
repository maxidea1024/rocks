#pragma once

#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/EffectCaptureIndex.h>
#include <Abilities/EffectRuntimeCondition.h>
#include <Abilities/EffectRuntimeExecution.h>
#include <Abilities/EffectRuntimeRule.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Abilities/MagnitudeRuntimeCalculation.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilityEffectReader;
class ObjectRegistry;
struct AbilityEffectTemplate;
struct AttributeRef;
struct EffectQuery;
struct LeveledValue;

namespace tags {
class TagDictionary;
struct TagRequirements;
struct TagSet;
} // namespace tags

// 게임이 만든 규칙, 조건, 계산이 에셋의 값을 실행 값으로 바꾸는
// 도구다(Docs/Design/Abilities 5.1절). 틀린 값은 규칙이 있는 자리의 잘못으로 모아 한 번에 알린다.
// 쿠킹 검사도 같은 길이라, 여기서 찾은 잘못은 쿠킹에서 드러난다.
//
// 아래의 Read 함수들은 잘못을 모으고도 성공을 돌려준다. 그때 out은 뜻이 없지만, 효과의 사본도
// 만들어지지 않으므로 부르는 쪽은 그대로 이어 가면 된다. 오류는 할당 실패처럼 만들기를 그만두어야
// 하는 것뿐이다.
//
// 사용 예:
//   LeveledValueTemplate radius;
//   if (auto read = reader.ReadLeveled(this->radius, radius); !read) {
//       return Result<UniquePtr<EffectRuntimeRule>>::Failure(read.Error());
//   }
//   return reader.MakeRule<BlastRuntime>(Move(radius));
class ROCKS_ABILITIES_API EffectDataReader {
public:
    EffectDataReader(const EffectDataReader&) = delete;
    EffectDataReader& operator=(const EffectDataReader&) = delete;

    // 실행 객체가 쓸 allocator다. 효과의 사본보다 오래 산다.
    Allocator& GetAllocator() const noexcept;
    // 태그 번호의 사전이다. 효과의 사본보다 오래 산다.
    const tags::TagDictionary& Dictionary() const noexcept;
    // 효과가 있는 에셋 Registry와 그 접근 문맥이다. 규칙의 하위 객체를 읽을 때 쓴다.
    ObjectRegistry& Assets() const noexcept;
    const ObjectAccessContext& Access() const noexcept;

    // 즉시 효과의 규칙인지다.
    bool IsInstant() const noexcept {
        return instant_;
    }

    // 잘못: 사전에 없는 태그.
    Result<void> ReadTags(const tags::TagSet& source, tags::TagIdSet& out) const noexcept;
    // 잘못: 사전에 없는 태그, 깨진 질의.
    Result<void> ReadRequirements(const tags::TagRequirements& source,
                                  tags::ResolvedTagRequirements& out) const noexcept;
    // 잘못: 유한하지 않은 수, 없는 테이블이나 행.
    Result<void> ReadLeveled(const LeveledValue& source, LeveledValueTemplate& out) const noexcept;
    // 잘못: 빈 수치, 없는 묶음이나 수치.
    Result<void> ReadAttribute(const AttributeRef& source, AttributeKey& out) const noexcept;
    // 잘못: 빈 질의, 태그와 수치의 잘못.
    Result<void> ReadQuery(const EffectQuery& source, AbilityEffectQuery& out) const noexcept;
    Result<void> CheckFinite(float value) const noexcept;

    // 계산이 읽을 수치를 말한다(5.5절). 계산할 때 context.Read(out)으로 읽는다. side의 주인에게서
    // 잡고, snapshot이면 적용 값을 만들 때의 수로 굳는다. 같은 것을 여러 번 말해도 된다. 잘못: 빈
    // 수치, 없는 묶음이나 수치, 계산이 아닌 규칙이나 조건에서 부름.
    //
    // 사용 예: MagnitudeCalculation과 EffectExecution을 본다.
    Result<void> Capture(const AttributeRef& attribute, AttributeCaptureSide side, bool snapshot,
                         EffectCaptureIndex& out) const noexcept;
    Result<void> Capture(const AttributeKey& attribute, AttributeCaptureSide side, bool snapshot,
                         EffectCaptureIndex& out) const noexcept;

    // 규칙이 스스로 찾은 잘못이다. problem은 영어 설명이고 정적 문자열이어야 한다. 예: "the radius
    // must be positive".
    Result<void> Reject(const char* problem) const noexcept;

    // 실행 객체를 만든다.
    template <class T, class... Args>
    Result<UniquePtr<EffectRuntimeRule>> MakeRule(Args&&... args) const noexcept {
        return Make<EffectRuntimeRule, T>(Forward<Args>(args)...);
    }

    template <class T, class... Args>
    Result<UniquePtr<EffectRuntimeCondition>> MakeCondition(Args&&... args) const noexcept {
        return Make<EffectRuntimeCondition, T>(Forward<Args>(args)...);
    }

    template <class T, class... Args>
    Result<UniquePtr<MagnitudeRuntimeCalculation>> MakeCalculation(Args&&... args) const noexcept {
        return Make<MagnitudeRuntimeCalculation, T>(Forward<Args>(args)...);
    }

    template <class T, class... Args>
    Result<UniquePtr<EffectRuntimeExecution>> MakeExecution(Args&&... args) const noexcept {
        return Make<EffectRuntimeExecution, T>(Forward<Args>(args)...);
    }

private:
    friend class AbilityEffectReader;

    // captured에 계산이 말한 수치의 번호를 모은다. 계산이 아니면 null이다.
    EffectDataReader(AbilityEffectReader& reader, AbilityEffectTemplate& effect,
                     Array<uint32>* captured = nullptr) noexcept;

    template <class Base, class T, class... Args>
    Result<UniquePtr<Base>> Make(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(GetAllocator(), Forward<Args>(args)...);
        return made ? Result<UniquePtr<Base>>::Success(UniquePtr<Base>(Move(made.Value())))
                    : Result<UniquePtr<Base>>::Failure(made.Error());
    }

    AbilityEffectReader& reader_;
    AbilityEffectTemplate& effect_;
    Array<uint32>* captured_ = nullptr;
    bool instant_ = false;
};

} // namespace rocks
