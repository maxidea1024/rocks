#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorValueEditors.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 id를 담은 struct 행의 에셋 칸 인자다(MakeAssetReferenceCell). 이름은 칸이 빌려 쥔다(정적
// 글이어야 한다).
struct InspectorAssetReferenceArgs {
    // 에셋 id(AssetId) 멤버의 도구 이름이다.
    StringView assetMember{};
    // 에셋 대표 형식의 도구 이름(Name)을 함께 쓸 멤버다. 비우면 쓰지 않는다. 에셋을 지우면 이
    // 멤버도 None이다. 편집할 수 있는 필드(Edit)여야 한다 — DisplayOnly면 쓰기가
    // PermissionDenied다.
    StringView classMember{};
    // 고를 수 있는 대표 형식이다(파생 포함). 0이면 모든 형식이다.
    TypeId allowedType{};
    // allowedType 안에서 더 좁힐 형식 거름이다(allowedTypes·excludedTypes). 서로 다른 형식 몇
    // 개만 받을 때 쓴다. 정적 저장이어야 한다. null이면 거르지 않는다.
    const FieldEditorMeta* filters = nullptr;
    // 참이면 행이 편집 가능해도 고르기를 끈다(찾아가기는 둔다).
    bool readOnly = false;
};

// 에셋 id와 형식 이름을 담은 struct의 값 칸이다(Docs/Design/RocksStrata 33.13절 11). 다른 에셋
// 칸과 같은 모양이고(썸네일·메뉴 콤보·Use Selected·찾아가기·끌어 놓기), 두 멤버를 Transaction
// 하나로 쓴다. struct 공장 안에서 부른다. 그 공장은 멤버 행을 숨겨 등록한다.
//
// 오류: 멤버가 없는 행 NotFound, assetMember가 AssetId가 아님 TypeMismatch, 할당·요소 만들기 실패.
//
// 사용 예:
//   Result<InspectorValueCell> MakeReferenceCell(const InspectorValueArgs& args) noexcept {
//       return MakeAssetReferenceCell(args, {.assetMember = "assetId",
//                                            .classMember = "expectedClass",
//                                            .allowedType = GeneratedType<Texture>::Id()});
//   }
//   (void)editors.RegisterStruct(GeneratedType<MaterialAssetReference>::Id(), "EditorMaterial",
//                                &MakeReferenceCell,
//                                {.showMembers = false,
//                                 .valueWidth = ui::PropertyGridAssetValueWidth});
ROCKS_INSPECTOR_API Result<InspectorValueCell>
MakeAssetReferenceCell(const InspectorValueArgs& args,
                       const InspectorAssetReferenceArgs& reference) noexcept;

} // namespace rocks::editor
