#pragma once

#include <MaterialCompiler/MaterialIrType.h>

namespace rocks::material {

struct MaterialContextValue;

// 문맥 값의 IR 형이다(Docs/Design/MaterialSystem 6.9절 — lowering이 Extern 값을 만들 때 쓰는 규칙
// 그대로). Float·Int·UInt·Double 1–4 성분, Bool·StaticBool은 Bool 1, Float3x3·Float4x4는 행렬이다.
// 굽기 해석기(Docs/Design/Ignis 14.9.2절 "형 계약")가 모듈의 Extern 형을 이 함수로 대조한다(같은
// 규칙을 두 벌 두지 않는다).
//
// 사용 예:
//   IrType type;
//   if (!MaterialContextValueIrType(MaterialContextValues()[index], type)) { /* IR 형이 없는 값 */
//   }
//
// 반환: 형이 있으면 참이고 out을 채운다. 텍스처 서술자 등 IR 수 형이 없는 값이면 거짓이다.
ROCKS_MATERIALCOMPILER_API bool MaterialContextValueIrType(const MaterialContextValue& value,
                                                           IrType& out) noexcept;

} // namespace rocks::material
