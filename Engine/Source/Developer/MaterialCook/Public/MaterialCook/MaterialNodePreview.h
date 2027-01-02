#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialPreviewRoot.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

// 그래프 노드 하나의 결과를 색으로 그리는 UI 머티리얼을 메모리에서 만든다
// (Docs/Design/MaterialEditor 12.5b절 MED32·MED42·MED43). 번역, 원문 쓰기, 상수, 표 연결은 쿠킹과
// 같은 함수다. 패키지와 너겟은 쓰지 않는다. 셰이더는 bundle을 개발 묶음 표의 노드 미리보기 칸에
// 올리면 컴파일된다.
//
// 사용 예:
//   MaterialTranslationPrepared prepared(allocator);
//   ... prepared.Prepare(gather, catalog, material) ...
//   MaterialNodePreview preview(allocator);
//   auto built = BuildMaterialNodePreview({.names = names, .catalog = catalog,
//                                          .prepared = prepared, .formatId = format,
//                                          .target = target}, node, preview);
//   if (built && preview.IsReady()) { ... preview.bundle을 올리고 artifacts로 브러시를 만든다 ... }
//   else if (built) { ... preview.problem을 보인다 ... }
//
// 스레드: Registry 소유 스레드 전용이다(MaterialTranslationPrepared와 같다).
namespace rocks {

class MaterialCookCatalog;
class MaterialTranslationPrepared;
class NamePool;

namespace material {

class MaterialAttributeTable;
struct MaterialTranslation;
struct MaterialTranslationInput;

} // namespace material

struct MaterialNodePreviewInputs {
    NamePool& names;
    const MaterialCookCatalog& catalog;
    // 그래프에 출력 노드가 있어야 한다(HasMaterialOutput). 그림의 텍스처는 prepared.References()의
    // 순서로 준다.
    const MaterialTranslationPrepared& prepared;
    // 셰이더를 만들 형식이다.
    StringView formatId;
    material::MaterialTranslationTarget target{};
    const material::MaterialAttributeTable* attributes = nullptr;
    // 번역할 노드가 결과 노드면 그 핀에 이은 값을 그린다(MaterialAttributeSource::pin).
    StringView outputPin{};
    // 그 값이 속성 집합일 때 그릴 속성이다. 비었으면 Base Color다.
    StringView attribute{};
};

struct MaterialNodePreview {
    explicit MaterialNodePreview(Allocator& allocator) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator),
          problem(allocator) {
    }

    // 그릴 수 있는가다. 아니면 problem이 까닭이다.
    bool IsReady() const noexcept {
        return bundle.Get() != nullptr;
    }

    // Material의 같은 이름 필드와 같은 내용이다(artifact와 형식 표는 하나씩).
    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    // 개발 묶음 표에 올릴 셰이더 묶음이다.
    SharedPtr<const shader::DevelopmentMaterialBundle> bundle;
    // 색으로 바꾸기 전 값의 채널 수다(1–4).
    uint8 components = 0;
    // 그리지 못하는 까닭이다(번역 오류 문구, 영어).
    String problem;
};

// 뷰포트로 노드를 볼 때의 기본 속성이다(MaterialEditor 12.5b절 MED49 — UE
// FMatExpressionPreview). UserInterface와 PostProcess는 도메인을 지키고 나머지는 Surface다. 나머지
// 속성은 기본값이다: 불투명, 한쪽 면. root가 Color면 Unlit, 아니면 Default Lit이다.
// keepsBlendMode면 블렌드 모드도 material의 것이다(함수 미리보기 — UE는 PreviewBlendMode를 쓴다).
ROCKS_MATERIALCOOK_API material::MaterialTraitsDesc
MakeNodeViewTraits(const material::MaterialTraitsDesc& material, material::MaterialPreviewRoot root,
                   bool keepsBlendMode = false) noexcept;

// 뷰포트로 볼 노드를 쿠킹과 같게 번역한다(MED49). input.previewNode는 볼 노드이고 input의 traits는
// 이 함수가 채우는 traits를 가리켜야 한다. material은 머티리얼 자신의 속성이다. 표면이나 속성
// 묶음을 내는 노드는 조명을 받는 속성으로 한 번 더 번역한다. 함수를 보이는 임시 머티리얼
// (IsFunctionPreviewGraph)이면 블렌드 모드를 지킨다. 그래프의 잘못은 out의 진단이다. 오류:
// TranslateMaterial의 오류.
ROCKS_MATERIALCOOK_API Result<void> TranslateNodeView(Allocator& allocator,
                                                      const material::MaterialTraitsDesc& material,
                                                      material::MaterialTranslationInput& input,
                                                      material::MaterialTraitsDesc& traits,
                                                      material::MaterialTranslation& out) noexcept;

// node의 첫 출력을 색으로 그리는 머티리얼을 out에 만든다(out을 비우고 채운다). 그래프의 잘못은
// 오류가 아니라 problem이다. 오류: node가 없거나 출력이 없거나 그래프에 출력 노드가 없음
// InvalidArgument, 표 연결 실패, 할당 실패. 에디터 데이터 없는 빌드에서는 Unsupported다.
ROCKS_MATERIALCOOK_API Result<void>
BuildMaterialNodePreview(Allocator& allocator, const MaterialNodePreviewInputs& inputs, Guid node,
                         MaterialNodePreview& out) noexcept;

} // namespace rocks
