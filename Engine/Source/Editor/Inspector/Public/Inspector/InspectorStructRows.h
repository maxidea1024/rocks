#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// AddStructFieldRows가 더할 struct다.
struct InspectorStructRows {
    // 기준 타입에서 그 struct까지의 필드 경로다(InspectorCustomRow::field 문법). 비우면 기준 타입
    // 자신이다.
    StringView path{};
    // 그 struct의 schema다.
    const TypeSchema* schema = nullptr;
    // 참을 준 필드만 더한다(비면 모두). 함수가 끝날 때까지만 부른다.
    Delegate<bool(const FieldSchema&)> filter{};
};

// 배치 함수에서 struct의 필드마다 필드 경로 행을 하나씩 더한다(Docs/Design/RocksStrata 29장
// ST6d10). 배열 원소나 InstancedStruct에 담긴 struct를 묶음 행 없이 맨 위 범주에 펼쳐 보일 때 쓴다.
// 행은 선언 차례이고, 필드의 범주에 들어가며, 고급 필드는 고급 행이다. 노출하지 않은 필드, 범주가
// 없는 필드, 인라인 토글(짝 필드 행의 체크 상자)은 뺀다. 경로가 가리키는 자리가 다른 struct면 그
// 행은 없고 Warning이다. 행 이름표(tag)는 필드 도구 이름이다.
//
// 오류: schema가 null이거나 편집 정보가 없음 InvalidArgument, EditCategory·AddCustomRow의 오류
// (배치 함수가 그대로 돌려주면 그 배치의 기록이 모두 버려진다).
//
// 사용 예(고른 프로필 하나만 보이는 배치):
//   (void)layout.HideField("profiles");
//   return AddStructFieldRows(layout, {.path = "profiles[2]",
//                                      .schema = &GeneratedType<PreviewProfile>::Schema()});
ROCKS_INSPECTOR_API Result<void> AddStructFieldRows(InspectorLayoutBuilder& layout,
                                                    const InspectorStructRows& rows) noexcept;

} // namespace rocks::editor
