#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;
class PrebakedFontMetrics;
enum class FontCacheType : uint8;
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

// 미리 구운 글꼴 font의 페이지 텍스처들을 페이지 번호의 차례로 pages 끝에 더한다. 오류: font나
// 텍스처를 읽지 못함(Registry 오류), 할당 실패. 스레드: registry 소유 스레드.
ROCKS_FONT_API Result<void> ReadPrebakedFontPages(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  ObjectHandle font,
                                                  Array<AssetId>& pages) noexcept;

// Font 에셋이 필요할 때 그리는(OnDemand) 글꼴인지 미리 구운(Prebaked) 글꼴인지다. 오류: font를 읽지
// 못함(Registry 오류). 스레드: registry 소유 스레드.
ROCKS_FONT_API Result<FontCacheType> ReadFontCacheType(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle font) noexcept;

} // namespace rocks
