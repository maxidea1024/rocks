#pragma once

#include "BakeMaterialWarpInputs.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>

// WARP 대조 경우의 IR 조립 도우미다(Docs/Design/Ignis 14.9.2절 IG4a2c). 대조할 연산의 피연산자는
// 실행 값이다(IrBuilder·DXC가 상수 식을 접는다): 피연산자 a는 TexCoord 채널 2a·2a + 1에서 온다(버퍼
// 모드는 픽셀 버퍼 값, 정점 단계는 꼭짓점 UV + (k, k)). 결과는 Preview(Float4)에 담는다 — 담기
// 연산도 같은 모듈이라 CPU·GPU가 같이 계산한다.
//
// 실패: 빌더 호출이 실패하면 처음 실패를 기록하고 NoIrValue를 돌려준다. 뒤 호출은 NoIrValue
// 피연산자로 다시 실패하므로 경우 함수는 끝에 Failed()만 보면 된다.
//
// 사용 예:
//   WarpCaseBuilder b(builder);
//   const IrValueId x = b.Operand(0, 3);
//   const IrValueId preview = b.Pack(b.Take(b.Ir().Unary(IrOp::Sin, x)));
//   if (b.Failed()) { ... }
namespace rocks::bake_material_warp {

class WarpCaseBuilder {
public:
    explicit WarpCaseBuilder(material::IrBuilder& builder) noexcept : builder_(builder) {
    }

    WarpCaseBuilder(const WarpCaseBuilder&) = delete;
    WarpCaseBuilder& operator=(const WarpCaseBuilder&) = delete;

    material::IrBuilder& Ir() noexcept {
        return builder_;
    }

    bool Failed() const noexcept {
        return failed_;
    }

    // 처음 실패의 오류다(실패가 없으면 None).
    ErrorCode Error() const noexcept {
        return error_;
    }

    // 성공이면 값, 실패면 기록하고 NoIrValue다.
    material::IrValueId Take(Result<material::IrValueId> result) noexcept;

    // 값의 형이다(NoIrValue면 Float1).
    material::IrType TypeOf(material::IrValueId value) const noexcept;

    // 이름의 문맥 값이다(형은 문맥 값 테이블, 빈도는 lowering 규칙 —
    // LoweringContext.cpp:599–609).
    material::IrValueId ContextValue(StringView name,
                                     Span<const material::IrValueId> arguments) noexcept;
    material::IrValueId TexCoord(uint32 channel) noexcept;
    material::IrValueId VertexColor() noexcept;
    material::IrValueId WorldPosition() noexcept;
    material::IrValueId TangentToWorld() noexcept;
    material::IrValueId CameraViewToTranslatedWorld() noexcept;
    material::IrValueId PixelNormal() noexcept;

    // Float 피연산자 index(0–3)의 앞 components(1–4) 성분이다.
    material::IrValueId Operand(uint32 index, uint8 components) noexcept;
    // scalar 종류 피연산자다: Float는 Operand, Int·UInt는 Convert(정수 값 — 경우의 integral),
    // Bool은 Operand > 0, Double은 world 위치 성분 index, index + 1, …(3으로 나눈 나머지)이다.
    material::IrValueId Typed(uint32 index, uint8 components, material::IrScalar scalar) noexcept;
    // value의 성분 하나다(Swizzle).
    material::IrValueId Component(material::IrValueId value, uint8 component) noexcept;
    // 상수다(접혀도 뜻이 같은 자리에만 쓴다 — 담기·기저 벡터·Swizzle 채우기).
    material::IrValueId FloatConstant(float value) noexcept;
    material::IrValueId FloatVector(const float* values, uint8 components) noexcept;
    material::IrValueId Zero(uint8 components) noexcept;
    material::IrValueId IntegerConstant(material::IrScalar scalar, uint32 bits,
                                        uint8 components) noexcept;

    // value를 Preview Float4에 담는다(14.9.2절 IG4a2c "Preview에 담기"): Float 네 성분 이하는 0을
    // 채우고, Int·UInt(성분 둘 이하)는 하위·상위 16 bit를 Float로, Bool은 0·1로, Double(성분 둘
    // 이하)은 (Convert(값), Convert(값 − A))로 담는다. A는 값에 가장 가까운 tile 배수(±3 tile
    // 안)이고 비교·Select로 고른다(개정 40). 행렬은 PackRow다.
    material::IrValueId Pack(material::IrValueId value) noexcept;
    // 행렬 matrix의 행 row를 기저 벡터와의 MatrixMultiply로 꺼내 담는다.
    material::IrValueId PackRow(material::IrValueId matrix, uint32 row) noexcept;

    // Preview 말고 모듈에 더할 결과다(CustomizedUv·Normal). 오류: 칸이 가득 참.
    void AddResult(material::IrEntry entry, StringView slot, material::IrValueId value) noexcept;

    Span<const material::IrResult> Extras() const noexcept {
        return Span<const material::IrResult>(extras_, extraCount_);
    }

private:
    static constexpr uint32 MaxExtras = 10;

    material::IrValueId Fail(ErrorCode error) noexcept;
    // 성분 넷까지의 값 둘을 (a.x, b.x, a.y, b.y)로 엮는다(성분 하나면 (a, b, 0, 0)).
    material::IrValueId Interleave(material::IrValueId first, material::IrValueId second,
                                   uint8 components) noexcept;

    material::IrBuilder& builder_;
    material::IrResult extras_[MaxExtras];
    uint32 extraCount_ = 0;
    ErrorCode error_ = ErrorCode::None;
    bool failed_ = false;
};

} // namespace rocks::bake_material_warp
