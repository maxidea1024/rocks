#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// 커브 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.5절). 성분
// 수·useLut·LUT 사본·성분 커브 사본(useLut 거짓 길)을 가진다. 인스턴스 데이터는 없다. 함수 하나를
// 결합한다(이름·판 0·specifier 없음·입력 1·출력 = 성분 수). VM 함수는 worker가 동시에
// 부른다(읽기만).
class PlumeCurvePortRuntime final : public PlumePortRuntime {
public:
    // function은 class 서술의 함수 이름(정적 수명)이다. components는 성분 수(1–4)다. curves는
    // useLut이 거짓일 때 성분 수만큼, 참이면 비어 있다(LUT 길은 커브를 읽지 않는다).
    PlumeCurvePortRuntime(StringView function, uint32 components, bool useLut, PlumeCurveLut lut,
                          Array<TangentCurve> curves) noexcept;

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    // word 0–2는 minTime·invTimeRange·samplesMinusOne bit, word 3은 LUT 첫 값의 data 번호이고 LUT
    // 값 bit를 data에 더한다(08.28.4절). useLut이 거짓이면 InvalidArgument와 Error 로그다(GPU는
    // LUT로만 표본 — 조용히 0 LUT를 쓰지 않음, PUD488).
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;

    uint32 Components() const noexcept {
        return components_;
    }

    const PlumeCurveLut& Lut() const noexcept {
        return lut_;
    }

    // 키 길(useLut 거짓)에서만 부른다(component < Components()).
    const TangentCurve& Curve(uint32 component) const noexcept {
        return curves_[component];
    }

private:
    StringView function_;
    uint32 components_;
    bool useLut_;
    PlumeCurveLut lut_;
    Array<TangentCurve> curves_;
};

} // namespace rocks
