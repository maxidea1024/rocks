#pragma once

#include <AnimationGraph/AnimationGraphParameter.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 파라미터 하나를 클립보드의 글로 옮긴다(Docs/Design/AnimationGraph 24.7절). 다른 그래프나 다른
// 편집기에도 붙일 수 있게 이름을 글자로 적는다.
//
// 글은 JSON 객체 하나다. value에는 타입이 쓰는 칸만 적는다.
//   {"format":"Rocks.AnimationParameter","version":1,"name":"Speed","type":"Float","value":1.5,
//    "tooltip":"Speed on the ground"}
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   if (WriteAnimationParameterText(parameter, names, text)) { clipboard.SetText(text.View()); }
//   if (IsAnimationParameterText(clipped, allocator)) {
//       auto parameter = ReadAnimationParameterText(clipped, names, allocator);
//   }
namespace rocks {

// parameter를 out 끝에 쓴다. 설명은 원문만 쓴다. 번역의 키는 옮기지 않는다.
//
// 오류: 이름이 규칙에 맞지 않거나 타입과 값이 바르지 않음(유한하지 않은 수, 너무 긴 이름 값)
// InvalidArgument, 글이 읽을 수 있는 크기(1 MiB)를 넘음 CapacityExceeded, 이름과 할당의 오류.
// 실패하면 out에 쓰다 만 글이 남는다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
WriteAnimationParameterText(const AnimationGraphParameter& parameter, NamePool& names,
                            StringBuilderBase& out) noexcept;

// text가 파라미터의 글인지다. 붙여넣기를 켤지 정할 때 쓴다. 내용이 바른지는 읽어야 안다. 할당에
// 실패하면 거짓이다.
ROCKS_ANIMATIONGRAPHTOOLS_API bool IsAnimationParameterText(StringView text,
                                                            Allocator& allocator) noexcept;

// text를 읽는다. 이름은 names에 넣는다.
//
// 오류: 파라미터의 글이 아님 InvalidArgument, 더 새 버전 Unsupported, 이름이 규칙에 맞지 않거나
// 타입과 값이 없거나 바르지 않음 CorruptData, 이름과 할당의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<AnimationGraphParameter>
ReadAnimationParameterText(StringView text, NamePool& names, Allocator& allocator) noexcept;

} // namespace rocks
