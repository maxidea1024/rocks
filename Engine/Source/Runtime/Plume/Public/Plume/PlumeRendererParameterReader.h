#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Plume/PlumeRendererParameterBinding.h>
#include <Plume/PlumeRendererParameterPolicy.h>
#include <Plume/PlumeRendererParameterRead.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <Plume/PlumeSimUserParameter.h>

namespace rocks {

class ParticleBuffer;
class PlumeDataSetLayout;
class PlumeParameterStore;
struct PlumeEngineFrame;

// 렌더러 layout의 입자가 아닌 binding(System·이미터·User·엔진 값) 값을 읽는다(UE RendererBindings
// 저장소 대응 — Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절, PUD231·232).
// Build가 이름마다 근원을 정하고, 인스턴스가 tick 직후 Read로 값을 읽는다. Light·Sprite·Mesh가
// 같이 쓴다.
//
// 사용 예:
//   PlumeRendererParameterReader reader(allocator);
//   (void)reader.Build(layout.ParameterBindings(), PlumeRendererParameterPolicy::Attribute,
//                      compiled.instanceLayout, settings.userParameters);
//   // 저장소 LayoutVersion이 바뀌면 다시 푼다.
//   reader.ResolveUsers(instance.Users(), indices);
//   const PlumeInstanceDataRow at = instance.InstanceDataRow();
//   reader.Read(at.buffer, at.row, &instance.Frame(), &instance.Users(), indices, values);
//
// 수명: instanceLayout·users를 가리키지 않는다(열 배치·이름·타입을 복사). 스레드: 한 스레드에서
// 쓴다.
class ROCKS_PLUME_API PlumeRendererParameterReader {
public:
    explicit PlumeRendererParameterReader(Allocator& allocator) noexcept;

    // bindings 원소마다 근원을 정한다(policy 규칙 — 10.16.2절 표). 이름을 찾지 못해도 오류가 아니다
    // (속성 binding은 Default, enabled binding은 Zero — 경고 없음, UE와 같다). 다시 부르면 앞
    // 결과를 지운다.
    //
    // 오류: OutOfMemory, 엔진 타입 등록 오류(enabled 정책 — PlumeEngineConstantType). 오류면 원소가
    // 0개인 상태로 돌아간다.
    Result<void> Build(Span<const PlumeRendererParameterBinding> bindings,
                       PlumeRendererParameterPolicy policy,
                       const PlumeDataSetLayout& instanceLayout,
                       Span<const PlumeSimUserParameter> users) noexcept;

    // User 원소의 저장소 번호를 indices에 둔다(이름·타입이 같은 것, 없으면 −1 → 읽으면 Zero). 그 밖
    // 원소는 −1이다. 인스턴스 User 저장소의 LayoutVersion()이 바뀌면 다시 부른다.
    // indices 크기가 Count()와 다르면 Fatal(호출자 계약).
    void ResolveUsers(const PlumeParameterStore& users, Span<int32> indices) const noexcept;

    // 값을 out(Build 원소 차례)에 읽는다. 인스턴스 속성은 instances가 null이거나 row가 범위 밖이면
    // Zero, User는 users가 null이거나 번호 −1·타입이 다르면 Zero, 엔진 값은 frame이 null이면
    // Zero다. out·userIndices 크기가 Count()와 다르거나 instances가 instanceLayout의 버퍼가
    // 아니면(열이 모자람) Fatal(호출자 계약 — PlumeScriptInputPlan과 같다).
    void Read(const ParticleBuffer* instances, int32 row, const PlumeEngineFrame* frame,
              const PlumeParameterStore* users, Span<const int32> userIndices,
              Span<PlumeRendererParameterValue> out) const noexcept;

    usize Count() const noexcept {
        return reads_.Size();
    }

    // 원소마다 근원이다(Build 원소 차례). 다음 Build나 이동 전까지만 유효하다.
    Span<const PlumeRendererParameterRead> Reads() const noexcept {
        return reads_.View();
    }

private:
    Array<PlumeRendererParameterRead> reads_;
};

} // namespace rocks
