#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeIrType.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 값의 HLSL 타입이다(6.12.9절 PU4d4): 성분 형(float·int·bool)과 모양(스칼라, 벡터 2–4,
// 행렬 4×4 — half는 float). 성분은 행 우선(행렬 행 r의 열 c는 r × 4 + c)이다. columns 0은 오류
// 타입이다(메시지를 이미 남겼다).
struct FrontCodeType {
    PlumeIrType base = PlumeIrType::Float;
    uint8 columns = 0;
    uint8 rows = 1;

    constexpr bool IsValid() const noexcept {
        return columns != 0;
    }

    constexpr bool IsMatrix() const noexcept {
        return rows > 1;
    }

    constexpr bool IsScalar() const noexcept {
        return columns == 1 && rows == 1;
    }

    constexpr uint32 Count() const noexcept {
        return static_cast<uint32>(columns) * rows;
    }

    friend constexpr bool operator==(FrontCodeType left, FrontCodeType right) noexcept {
        return left.base == right.base && left.columns == right.columns && left.rows == right.rows;
    }
};

} // namespace rocks::plume_compiler_detail
