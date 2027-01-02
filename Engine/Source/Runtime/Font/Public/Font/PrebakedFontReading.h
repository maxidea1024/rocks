#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;
class PrebakedFontMetrics;
struct ObjectAccessContext;

// Font 에셋 font를 미리 구운 글꼴로 읽어 metrics에 담는다(Docs/Design/Font 18.6절). 성공 값은 그릴
// 수 없는 까닭이고, 그릴 수 있으면 null이다: 필요할 때 그리는(OnDemand) 글꼴이거나 ValidateFont가
// 거부하는 글꼴이다. 까닭이 있으면 metrics는 그대로다. allocator는 부르는 동안만 쓴다.
//
// 오류: font를 읽지 못함(Registry 오류), 할당 실패. 스레드: registry 소유 스레드.
//
// 사용 예:
//   PrebakedFontMetrics metrics(allocator);
//   auto problem = ReadPrebakedFontMetrics(registry, access, object, allocator, metrics);
//   if (!problem) { return Result<void>::Failure(problem.Error()); }
//   if (problem.Value() != nullptr) { Log::Warning(..., problem.Value()); }
ROCKS_FONT_API Result<const char*> ReadPrebakedFontMetrics(ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle font, Allocator& allocator,
                                                           PrebakedFontMetrics& metrics) noexcept;

} // namespace rocks
