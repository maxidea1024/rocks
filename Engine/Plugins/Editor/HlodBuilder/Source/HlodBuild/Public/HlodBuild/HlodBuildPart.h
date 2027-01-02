#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Hlod/HlodLayerKind.h>
#include <HlodBuildInterface/HlodSource.h>

namespace rocks {

// 빌더 이름이다. 층의 종류와 같은 이름을 쓴다.
inline constexpr StringView HlodInstancesBuilderName = "Instances";
inline constexpr StringView HlodMergeBuilderName = "Merge";
inline constexpr StringView HlodSimplifyBuilderName = "Simplify";
inline constexpr StringView HlodWrapBuilderName = "Wrap";

// 셀 하나와 층 하나의 소스 가운데 빌더 하나가 구울 몫이다.
struct HlodBuildPart {
    explicit HlodBuildPart(Allocator& allocator) noexcept : builder(allocator), sources(allocator) {
    }

    // HlodBuilderTable에서 찾을 이름이다.
    String builder;
    // 층의 Merge 설정에서 머티리얼을 굽지 않고 합칠지다(HlodBatching::MeshSections).
    bool keepsMaterials = false;
    // 받은 차례 그대로다.
    Array<HlodSource> sources;
};

// 층의 종류가 쓰는 빌더의 이름이다. Custom이면 custom이다.
ROCKS_HLODBUILD_API StringView HlodLayerBuilderName(HlodLayerKind kind, StringView custom) noexcept;

// 소스를 구울 빌더마다 나눈다(Docs/Design/Hlod 4.1절 "나누기"). 차례는 UE와 같다: Component의
// hlodBatching, 그 종류의 자기 빌더, 층의 빌더. sources의 값은 parts로 옮겨 간다. 빈 몫은 없다.
//
// 사용 예:
//   Array<HlodBuildPart> parts(allocator);
//   auto split = SplitHlodSources(allocator, HlodLayerBuilderName(layer.kind, custom), sources,
//                                 parts);
//
// 오류: 할당 실패.
ROCKS_HLODBUILD_API Result<void> SplitHlodSources(Allocator& allocator, StringView layerBuilder,
                                                  Array<HlodSource>& sources,
                                                  Array<HlodBuildPart>& parts) noexcept;

} // namespace rocks
