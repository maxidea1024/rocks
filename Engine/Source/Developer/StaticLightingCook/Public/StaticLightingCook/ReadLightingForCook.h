#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Result.h>
#include <StaticLighting/LightingPart.h>

namespace rocks {

// 다른 에셋의 쿠킹(context)이 조명 자료 lighting의 결과를 자기 패키지에 옮길 때 읽는다
// (Docs/Design/Ignis 14.17.4절 — 스트리밍 레벨의 쿠킹이 셀마다 나눠 싣는다). 자료 패키지는
// context.dependencies로 연다.
//
// out은 자료의 표를 그대로 담는다. 다른 점은 셋이다.
// - atlas 칸은 텍스처 id다. 프로파일이 쓰지 않는 역할의 칸은 비운다(자료 자신의 쿠킹과 같은 판정).
// - 깊이 맵과 볼륨 층의 ref는 자료 패키지의 bulk를 가리킨다. byte는
//   context.dependencies->BulkSource(lighting.id)로 읽는다.
// - 에디터 데이터 칸은 instances의 owner·ownerIsPlacement만 채운다.
//
// 오류(진단은 context.failure — asset은 쿠킹하는 에셋): context의 필수 칸 없음 InvalidArgument,
// 자료 패키지를 열 수 없음, LevelLightingData가 아님 TypeMismatch, 손상·옛 판 CorruptPackage(error
// CorruptData), 쓰는 텍스처가 자료의 저장한 의존에 없거나(자료 패키지 안의 텍스처 포함) 자료
// 처리기가 빼는 텍스처임 MissingDependency(related = 그 텍스처, error NotFound — 자료를 다시
// 저장해야 한다), 할당 실패.
//
// 사용 예:
//   LightingPart lighting(allocator);
//   if (auto read = ReadLightingForCook(context, *entry, lighting); !read) { return read; }
//
// 스레드: context의 Registry 소유 스레드다.
ROCKS_STATICLIGHTINGCOOK_API Result<void> ReadLightingForCook(CookContext& context,
                                                              const AssetIndexEntry& lighting,
                                                              LightingPart& out) noexcept;

} // namespace rocks
