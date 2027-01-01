#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrModule.h>

// 화소의 모양(opacity mask와 pixel depth offset)이 시간이나 카메라에 따라 달라지는지 IR에서 찾는다
// (Docs/Design/VirtualShadows 9.7절). 그림자를 여러 프레임 동안 다시 쓰는 쪽이, 물체가 가만히
// 있어도 다시 그려야 하는 머티리얼을 가려내는 데 쓴다.
namespace rocks::material::detail {

// 그림자를 그릴 때마다 달라질 수 있는 문맥 값인가다. 시간, 카메라, 화면의 설정, 장면의 깊이와
// 색처럼 물체 밖의 것이다. 화면 위치와 프레임 번호로 만드는 잡음은 거짓이다. 잡음은 어느 프레임의
// 것이든 옳은 표본이고, 그것까지 세면 흐려지는 식생이 모두 매 프레임 다시 그려진다. name은 문맥 값
// 테이블(MaterialContextValues)의 이름이다.
ROCKS_MATERIALCOMPILER_API bool IsChangingContextValue(StringView name) noexcept;

// module의 opacity mask나 pixel depth offset이 위의 값에 닿는가다. usesMask가 거짓이면 opacity
// mask는 보지 않는다. ShadowPassSwitch는 그림자의 쪽만 본다. Custom HLSL은 무엇을 읽는지 알 수
// 없으므로 늘 닿는 것으로 본다. 오류: 할당 실패.
//
// 사용 예:
//   auto changes = PixelShapeChanges(module, blendMode == BlendMode::Masked, allocator);
//   if (!changes) { return Result<void>::Failure(changes.Error()); }
ROCKS_MATERIALCOMPILER_API Result<bool> PixelShapeChanges(const IrModule& module, bool usesMask,
                                                          Allocator& allocator) noexcept;

} // namespace rocks::material::detail
