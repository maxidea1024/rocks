#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <UiFramework/Numeric/NumericKind.h>

namespace rocks {

struct FieldSchema;
struct TypeSchema;

} // namespace rocks

namespace rocks::editor {

// 메시 Details가 모았다가 적용하는 설정 묶음의 종류다(Docs/Design/MeshEditor 18.3·18.7·19.5절).
enum class MeshSettingGroup : uint8 {
    // 정적 메시 LOD 하나의 축소 설정이다.
    Reduction,
    // 스킨 메시 LOD 하나의 축소 설정이다.
    SkeletalReduction,
    // 메시의 Polyte 설정이다.
    Polyte,
};

// 묶음의 값이다. 종류에 맞는 쪽만 쓴다.
struct MeshSettingValues {
    MeshReductionSettings reduction{};
    SkeletalMeshReductionSettings skeletalReduction{};
    VirtualGeometrySettings polyte{};
};

// 콤보 항목 하나다.
struct MeshSettingChoice {
    double value = 0.0;
    Text label;
    // 저장 값이 정확히 같을 때만 이 항목으로 보인다("Auto"처럼 수의 크기와 무관한 항목).
    bool exact = false;
    // 저장 값이 이 항목보다 크면 더 큰 항목을 먼저 고른다(목록 사이의 값은 올려 보인다).
    bool roundsUp = false;
};

// 설정 행 하나다. 필드 값은 모두 double로 옮긴다(정수·bool·enum·float 모두 그대로 담긴다).
struct MeshSettingRow {
    enum class Kind : uint8 {
        Check,
        Number,
        Choice,
    };

    // 필드 이름이다. 행 tag이고, 표시 이름과 범위를 이 필드의 메타데이터에서 읽는다.
    StringView field;
    Kind kind = Kind::Check;
    ui::NumericKind number = ui::NumericKind::Float;
    // 칸에 보이는 수 ÷ 저장 값이다(정적 메시와 Polyte의 비율은 100).
    double scale = 1.0;
    double (*get)(const MeshSettingValues& values) noexcept = nullptr;
    void (*set)(MeshSettingValues& values, double value) noexcept = nullptr;
    // 행이 보이는 때다. null이면 늘 보인다.
    bool (*shown)(const MeshSettingValues& values) noexcept = nullptr;
    // 콤보 항목을 out에 더한다(Choice).
    Result<void> (*choices)(Array<MeshSettingChoice>& out) noexcept = nullptr;
    // 툴팁이다. null이면 없다.
    const TextLiteral* toolTip = nullptr;
};

// 한 묶음의 가장 많은 행 수다.
inline constexpr usize MeshSettingMaxRows = 23;

// 묶음의 행이다(화면 차례).
//
// 사용 예:
//   for (const MeshSettingRow& row : MeshSettingRows(MeshSettingGroup::Reduction)) {
//       if (IsMeshSettingShown(row, values)) { ... }
//   }
Span<const MeshSettingRow> MeshSettingRows(MeshSettingGroup group) noexcept;
const TypeSchema& MeshSettingSchema(MeshSettingGroup group) noexcept;
// 행의 필드 스키마다. 없으면 null이다(필드 이름이 바뀌었다).
const FieldSchema* FindMeshSettingField(MeshSettingGroup group, const MeshSettingRow& row) noexcept;
bool IsMeshSettingShown(const MeshSettingRow& row, const MeshSettingValues& values) noexcept;

// 칸에 보일 수다(비율은 100을 곱하고 소수 넷째 자리에서 반올림한다 — 0.3이 30.000002로 보이지 않게
// 한다).
double ShownMeshSetting(const MeshSettingRow& row, const MeshSettingValues& values) noexcept;
// 칸의 수 shown을 필드에 쓴다.
void StoreMeshSetting(const MeshSettingRow& row, MeshSettingValues& values, double shown) noexcept;
// value에 가장 가까운 항목의 번호다. exact 항목은 값이 같을 때만 고르고, roundsUp 항목은 value
// 이상인 것을 먼저 고른다. 고를 것이 없으면 -1이다.
int32 FindMeshSettingChoice(Span<const MeshSettingChoice> choices, double value) noexcept;

// Polyte 위치 정밀도의 글이다: 격자 간격 2^-precision cm("1/16cm (0.0625cm)"). 콤보에 없는 값은
// 간격만 적는다("1/65536cm").
Text PolytePositionPrecisionText(int32 precision) noexcept;

// 두 묶음 값이 같은지다(group의 쪽만 본다).
bool AreMeshSettingsEqual(MeshSettingGroup group, const MeshSettingValues& left,
                          const MeshSettingValues& right) noexcept;

} // namespace rocks::editor
