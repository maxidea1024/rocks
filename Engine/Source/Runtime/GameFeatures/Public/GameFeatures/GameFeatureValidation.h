#pragma once

#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class StringBuilderBase;

// 기능 데이터 data(GameFeatureData)가 켤 수 있는 것인지 본다(Docs/Design/ModularGameplay 6.2절).
// 등록과 쿠킹이 같은 함수를 부른다. 차례대로 보고 첫 문제에서 멈춘다.
//   - 빈 action 칸(플러그인이 꺼져 클래스를 찾지 못한 것 포함)
//   - 쿠킹이 빼는 클래스(EditorOnly·Transient·Deprecated)의 action
//   - action 자신의 Validate
//
// 사용 예:
//   StringBuilder<256> problem(allocator);
//   if (auto valid = ValidateGameFeatureData(registry, access, data, allocator, problem); !valid) {
//       Log::Error(LogGameFeatures, "{Feature}: {Problem}", feature, problem.View());
//   }
//
// problem에는 문제일 때만 `action 2 (GameFeatureActionAddComponents): …` 꼴의 이유를 붙인다.
// 오류: 문제 InvalidArgument, GameFeatureData가 아님 TypeMismatch, Registry 오류, 할당 실패.
// allocator는 부르는 동안의 작업 메모리다. 스레드: registry의 소유 스레드.
ROCKS_GAMEFEATURES_API Result<void> ValidateGameFeatureData(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle data, Allocator& allocator,
                                                            StringBuilderBase& problem) noexcept;

} // namespace rocks
