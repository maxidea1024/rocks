#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatforms.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;
class MaterialCookCatalog;
struct MaterialPlatformStatistics;

} // namespace rocks

namespace rocks::material {

struct MaterialExpandedSite;

} // namespace rocks::material

namespace rocks::nodegraph {

struct GraphDocument;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AppliedAssetReader;
class MaterialAssetTitles;
struct MaterialPlatformShader;

// 형식마다 번역할 머티리얼이다(Docs/Design/MaterialEditor 14.6절). 가리키는 것은 쓰는 쪽의 Stop까지
// 산다.
struct MaterialPlatformSources {
    EditorPackageSet& packages;
    const AssetIndex& index;
    const MaterialCookCatalog& catalog;
    // Material이나 MaterialInstance 객체다.
    ObjectHandle material{};
    // null이 아니다.
    SharedPtr<const MaterialPlatforms> platforms;
    // 노드 이름에 에셋 이름을 넣는다(없으면 문서의 이름만 쓴다).
    const MaterialAssetTitles* titles = nullptr;
    // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
    AppliedAssetReader* applied = nullptr;
    // 이 창이 고치는 에셋이다. 늘 열린 판을 읽는다.
    AssetId edited{};
};

// 머티리얼을 platform과 quality로 번역해 out을 채운다. 번역하지 못한 까닭은 errors에 "노드: 글"로
// 더하고 성공을 돌려준다(out.IsReady가 거짓이다). shaders가 있고 비었으면 대표 셰이더도 담는다.
// 그래프를 끄는 중에는 부르지 않는다. 오류: 할당 실패.
//
// 사용 예:
//   MaterialPlatformStatistics statistics(allocator);
//   Array<String> errors(allocator);
//   (void)TranslateMaterialPlatform(allocator, sources, platform, quality, statistics, errors);
//   if (statistics.IsReady()) { Show(statistics.source.View()); }
Result<void> TranslateMaterialPlatform(Allocator& allocator, const MaterialPlatformSources& sources,
                                       const MaterialPlatform& platform,
                                       material::MaterialQualityLevel quality,
                                       MaterialPlatformStatistics& out, Array<String>& errors,
                                       Array<MaterialPlatformShader>* shaders = nullptr) noexcept;

// sources.material이 인스턴스면 부모 사슬 끝의 머티리얼이고, 머티리얼이면 자신이다. 오류: 객체를
// 읽지 못함, 부모 없음 NotFound.
Result<ObjectHandle> FindMaterialPlatformRoot(Allocator& allocator,
                                              const MaterialPlatformSources& sources) noexcept;

// document의 node(함수 안이면 sites로 찾은 부르는 노드)의 이름을 붙인 "노드: 경로와 글"을 out에
// 더한다. 오류: 할당 실패.
Result<void> AddMaterialPlatformError(Allocator& allocator, const MaterialPlatformSources& sources,
                                      const nodegraph::GraphDocument& document,
                                      Span<const material::MaterialExpandedSite> sites, Guid node,
                                      StringView message, Array<String>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
