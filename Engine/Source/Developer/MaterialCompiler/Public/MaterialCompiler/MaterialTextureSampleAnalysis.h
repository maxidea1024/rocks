#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTextureSample.h>
#include <MaterialSchema/MaterialTextureSampleFactor.h>

// 번역한 머티리얼이 텍스처를 메시 UV의 몇 배로 읽는지 구한다(Docs/Design/TextureStreaming 5.7.6절).
// 텍스처 스트리밍은 이것으로 화면에 필요한 mip을 정한다. 번역한 식만 보므로 장치가 필요 없고, 같은
// 머티리얼이면 결과가 늘 같다.
//
// 좌표가 메시 UV에 상수나 파라미터를 곱하고 더한 것이면 잰다(타일링, 패닝, 회전, 맞춤 UV). 노이즈나
// world 좌표처럼 식으로 알 수 없으면 Unmeasured다. 그 텍스처는 모든 mip을 올리므로 흐려지지 않는다.
//
// 사용 예:
//   Array<MaterialTextureSample> samples(allocator);
//   Array<MaterialTextureSampleFactor> factors(allocator);
//   if (auto found = FindMaterialTextureSamples(module, samples, factors); !found) { ... }
//   // samples는 module.Textures()의 slot마다 하나 이상이고 slot 번호 순이다.
namespace rocks::material {

// module의 텍스처 slot마다 읽는 방식을 samples에 쓴다. factors의 parameter는 module.Parameters()
// 번호다. 둘 다 비우고 시작하며 임시 표도 samples의 allocator를 쓴다. 어느 스레드에서나 부를 수
// 있다.
// 오류: 텍스처 피연산자가 module의 텍스처가 아니면 InvalidArgument, 할당 실패. 실패하면 두 목록은
// 비어 있다.
ROCKS_MATERIALCOMPILER_API Result<void>
FindMaterialTextureSamples(const IrModule& module, Array<MaterialTextureSample>& samples,
                           Array<MaterialTextureSampleFactor>& factors) noexcept;

} // namespace rocks::material
