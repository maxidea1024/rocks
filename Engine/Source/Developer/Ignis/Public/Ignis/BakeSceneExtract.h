#pragma once

#include <Core/Result.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks {

class World;

// World에서 굽기 장면을 뽑는다(Docs/Design/Ignis 14.8.4절 — UE Lightmass의 장면 내보내기 자리).
//
// 하는 일:
// - WorldSettings 굽기 설정을 검사하고(IGN026) forceNoPrecomputedLighting이면 Disabled(IGN027)로
//   끝낸다.
// - 편입된 모든 Level(파괴 대기 제외)에서 정적 메시 컴포넌트·광원·하늘·굽기 볼륨·portal을 모은다.
//   메시는 options.packages에서 열어 쿠킹과 같은 굽기 LOD를 빌드하고, 라이트맵 조건(14.8.4절 3항)을
//   판정해 할당과 진단을 만든다.
// - 장면 원점(메시 world 경계 중심을 cm 정수로 내림)을 기준으로 변환·위치를 담고, 14.8.3절 순서로
//   정렬해 번호를 다시 매긴다.
// - Error 진단이 있으면 status는 Blocked다(진단은 모두 모은다).
//
// 인자: world는 게임 스레드에서 읽기만 한다. out은 성공하면 통째로 바뀌고 실패하면 비운 값이다.
//
// 오류(진단이 아닌 실패): options.packages가 null이거나 buildLevels에 이 World의 Level이 아닌 것이
// 있으면 InvalidArgument, 유효 WorldSettings가 없으면 그 조회 오류, 같은 (key, subIndex, lod)
// 인스턴스가 둘이면 CorruptData(정상 World에서는 생기지 않는다), 객체 접근·키 만들기 오류, 할당
// 실패 OutOfMemory. 실패해도 추출이 연 패키지는 닫는다.
//
// 예:
//   BakeExtractOptions options;
//   options.packages = &packages;
//   BakeExtractResult result;
//   if (auto extracted = ExtractBakeScene(world, options, result); !extracted) { return extracted;
//   } if (result.status == BakeExtractStatus::Blocked) { /* 진단을 보여 주고 멈춘다 */ }
ROCKS_IGNIS_API Result<void> ExtractBakeScene(World& world, const BakeExtractOptions& options,
                                              BakeExtractResult& out) noexcept;

} // namespace rocks
