#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

// 머티리얼 인스턴스나 머티리얼 함수 인스턴스 에셋을 새로 만든다(Docs/Design/MaterialEditor 15.5절
// 15 — UE UMaterialInstanceConstantFactoryNew,
// FMaterialPropertyHelpers::OnClickedSaveNewMaterialInstance).
//
// 사용 예(고른 머티리얼의 인스턴스):
//   String folder(allocator);
//   String name(allocator);
//   (void)SuggestMaterialInstancePath(session, material, folder, name);   // "M_Rock_Inst"
//   ... 사용자가 이름을 확정한 뒤 ...
//   auto made = CreateMaterialInstance(session, {.path = path, .parent = material}, report);
//
// 스레드: 에셋 세션의 소유 스레드 전용이다.

// parent의 인스턴스를 둘 폴더와 비어 있는 이름("부모 이름_Inst", 차 있으면 뒤에 번호)이다. 부모가
// /Engine에 있으면 /Game이다. 오류: 색인에 없는 부모 NotFound, 경로 찾기의 오류, 할당 실패.
Result<void> SuggestMaterialInstancePath(EditorAssetSession& session, AssetId parent,
                                         String& folder, String& name) noexcept;

// 새 인스턴스가 덮을 파라미터 하나다. parameter는 키와 종류만 쓴다.
struct MaterialParameterAssignment {
    explicit MaterialParameterAssignment(Allocator& allocator) noexcept : parameter(allocator) {
    }

    MaterialInstanceParameter parameter;
    MaterialParameterValue value;
};

struct NewMaterialInstanceArgs {
    // 만들 논리 경로다. 차 있으면 다음 빈 경로다.
    StringView path{};
    // null이면 부모 없는 인스턴스다. 함수나 함수 인스턴스면 함수 인스턴스를 만든다.
    AssetId parent{};
    // 부모가 없을 때 만들 타입이다(null이면 MaterialInstance).
    TypeId type{};
    // 이 인스턴스가 덮은 파라미터를 함께 덮는다(null이면 덮은 것이 없다). 속성 override는
    // 옮기지 않는다 — 부모에게서 물려받는다(UE와 같다).
    AssetId parametersFrom{};
    // parametersFrom 다음에 덮는 값이다. 이 호출 동안만 산다.
    Span<const MaterialParameterAssignment> parameters{};
};

// 새 인스턴스를 만들어 저장하고 그 id를 준다. 되돌리기 기록 하나다. 오류: 부모나 값의 원본을 열지
// 못함, 부모가 머티리얼도 함수도 아니면 TypeMismatch, EditorAssetSession::CreateAsset의 오류.
Result<AssetId> CreateMaterialInstance(EditorAssetSession& session,
                                       const NewMaterialInstanceArgs& args,
                                       AssetOperationReport& report) noexcept;

// source의 지금 내용(저장하지 않은 편집 포함)을 path에 복사하고 그 id를 준다. path가 차 있으면
// 다음 빈 경로다. 되돌리기 기록 하나다. 오류: 색인에 없는 원본 NotFound,
// EditorAssetSession::FindFreePath·AdvancedCopy의 오류.
Result<AssetId> CopyMaterialInstance(EditorAssetSession& session, AssetId source, StringView path,
                                     AssetOperationReport& report) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
