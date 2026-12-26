#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutSettings.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

struct TangentCurve;

// 커브 포트 다섯의 공통 기반이다(UE UNiagaraDataInterfaceCurveBase).
// 설계: Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2절. 하위 class는 성분 커브
// 필드만 더하고 Curves·MutableCurves· DefaultExposedName으로 내놓는다. 같음·복사·실행 객체는 이
// 기반이 성분 커브로 한다.
// - useLut: 거짓이면 실행 객체가 키를 직접 평가한다(UE bUseLUT).
// - optimizeLut·overrideOptimizeThreshold·optimizeThreshold: LUT 최적화(실효 임계값은 override면
//   optimizeThreshold, 아니면 0.01 — PUD274).
// - exposeCurve·exposedName: 머티리얼 노출(PU9가 쓴다). exposedName이 비면 class 기본 이름이다
//   (UE ExposedName 기본값 — 같음 비교도 실효 이름으로 한다).
// - lut: 구운 LUT(사본만 채운다 — CopyToInternal·RebuildLut, 9.11.6절). 원본 객체에서는 비어 있다.
//
// 사용 예(효과 컴포넌트 override 객체를 게임 코드가 만듦):
//   curvePort.curve.TryAddKey(0.0f, 1.0f);
//   curvePort.curve.TryAddKey(1.0f, 0.0f);
//   (void)component.SetObject("User.Fade", handle);   // MakeRuntime이 굽는다
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API CurvePortBase : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit CurvePortBase(Allocator& allocator) noexcept;

    // 성분 커브를 차례대로(9.11.2절 테이블) out에 채우고 성분 수(1–4)를 돌려준다. 포인터는 이
    // 객체의 멤버이고 객체가 살아 있고 그 필드가 바뀌지 않는 동안 유효하다.
    // 사용 예:
    //   const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    //   const uint32 count = port.Curves(curves);
    //   const float red = curves[0]->Evaluate(age);
    virtual uint32 Curves(const TangentCurve* (&out)[PlumeCurveMaxComponents]) const noexcept = 0;
    // Curves와 같은 차례의 쓰기 자리다(CopyToInternal이 쓴다).
    virtual uint32 MutableCurves(TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept = 0;
    // exposedName이 빌 때의 이름이다(UE 생성자 값 — 예 "Float Curve"). 정적 수명 글이다.
    virtual StringView DefaultExposedName() const noexcept = 0;

    // 실효 굽기 설정이다(override 반영 — override가 꺼져 있으면 임계값은 optimizeThreshold와
    // 무관하게 PlumeCurveLutDefaultOptimizeThreshold). 사용 예:
    //   auto lut = PlumeBakeCurveLut(curves, port.LutSettings());
    PlumeCurveLutSettings LutSettings() const noexcept;
    // 키·설정에서 lut를 다시 굽는다(UE UpdateLUT의 LUT 부분). 오류: 할당 실패(lut는 그대로).
    Result<void> RebuildLut() noexcept;

    // 설정 칸(실효 exposedName)과 성분 커브(기본값·외삽·키 아홉 칸)를 비트로 비교한다. lut는 보지
    // 않는다(유도 데이터 — PUD275). other는 같은 class다(부르는 쪽이 본다).
    bool Equals(const PlumeDataPort& other) const noexcept final;
    // 설정 칸과 성분 커브를 복사한 뒤 사본의 lut를 굽는다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept final;
    // 실행 객체를 만든다. lut가 지금 입력으로 구운 것이면 그대로, 아니면 새로 굽는다(객체는 그대로
    // — 9.11.6절). 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept final;

    ROCKS_PROPERTY() bool useLut = true;
    ROCKS_PROPERTY() bool optimizeLut = true;
    ROCKS_PROPERTY() bool overrideOptimizeThreshold = false;
    ROCKS_PROPERTY() float optimizeThreshold = PlumeCurveLutDefaultOptimizeThreshold;
    ROCKS_PROPERTY() bool exposeCurve = false;
    ROCKS_PROPERTY() String exposedName;
    ROCKS_PROPERTY(ReadOnly) PlumeCurveLut lut;

protected:
    // 실행 객체의 Bind가 맞춰 볼 함수 이름이다(class 서술의 함수 — 정적 수명 글).
    virtual StringView SampleFunctionName() const noexcept = 0;
};

} // namespace rocks
