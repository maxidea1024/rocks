#pragma once

#include <Abilities/AttributeCaptureValue.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/Script/EffectScript.h>
#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

struct AttributeReadOptions;
struct EffectCaptureIndex;

// 수치를 읽는 Sparks 계산의 기반이다(Docs/Design/Abilities 9.7절). 직접 파생하지 않고
// EffectMagnitudeScript나 EffectExecutionScript에서 파생한다.
//
// name은 에셋의 captures에 적은 이름이고 ASCII 대소문자를 가리지 않는다. 그런 이름이 없으면
// Warning을 남기고 비었다. 원본이나 대상에 그 수치가 없으면 말없이 비었다.
//
// 사용 예(Sparks):
//   let armor = Read("Armor") ?? 0.0;
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_ABILITIES_API EffectCalculationScript : public EffectScript {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCalculationScript(Allocator& allocator) noexcept;
    ~EffectCalculationScript() noexcept;

    // 지금 값이다. 묶음이 자르기 전의 값이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<float> Read(StringView name) const noexcept;
    // 바탕값이나 더해진 몫을 읽는다. UpToChannel은 ReadUpTo로 읽는다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> ReadAs(StringView name, AttributeCaptureValue value) const noexcept;
    // 단계 0부터 channel까지만 더한 값이다. channel은 0부터 9다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> ReadUpTo(StringView name, int32 channel) const noexcept;
    // 원본과 대상이 그 태그를 가졌을 때 준 변경만 더한다. null인 태그는 보지 않는다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> ReadTagged(StringView name, AttributeCaptureValue value,
                               const tags::Tag& sourceTag,
                               const tags::Tag& targetTag) const noexcept;

    // 그 이름이 가리키는 수치다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    AttributeRef CapturedAttribute(StringView name) const noexcept;

private:
    Optional<float> ReadWith(StringView function, StringView name,
                             const AttributeReadOptions& options) const noexcept;
};

} // namespace rocks
