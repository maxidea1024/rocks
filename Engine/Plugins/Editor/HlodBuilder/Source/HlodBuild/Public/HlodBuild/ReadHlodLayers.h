#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodLayerSet.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
struct HlodCollectedSources;

// collected가 쓰는 층에서 부모를 끝까지 따라가 모두 읽고 검사한다(Docs/Design/Hlod 2.1절). 연
// 패키지는 닫는다.
//
// 사용 예:
//   HlodLayerSet layers(allocator);
//   auto read = ReadHlodLayers(allocator, packages, collected, layers);
//   if (read && !read.Value()) { ... layers.problem, layers.error를 알린다 ... }
//
// 거짓이면 어긋나거나 열 수 없는 층이 있는 것이고 out에 까닭이 있다. 오류: 할당 실패.
ROCKS_HLODBUILD_API Result<bool> ReadHlodLayers(Allocator& allocator, EditorPackageSet& packages,
                                                const HlodCollectedSources& collected,
                                                HlodLayerSet& out) noexcept;

// 층 하나와 그 위의 부모를 읽고 검사한다. 나머지는 위와 같다.
ROCKS_HLODBUILD_API Result<bool> ReadHlodLayer(Allocator& allocator, EditorPackageSet& packages,
                                               const AssetId& layer, HlodLayerSet& out) noexcept;

} // namespace rocks
