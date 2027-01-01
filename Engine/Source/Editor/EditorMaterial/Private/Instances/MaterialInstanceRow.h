#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <MaterialCook/MaterialParameterValue.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class MaterialParameterObject;

// 인스턴스 창의 줄이다(Docs/Design/MaterialEditor 15.5절). 인스턴스가 배열로 담는 것(파라미터의
// override, 켜고 끈 사용 대상, 사용자 scene texture의 이름)마다 줄 하나다.
enum class MaterialInstanceRowKind : uint8 {
    Parameter,
    // 머티리얼의 사용 대상이다(정점 입력 타입 하나).
    VertexInput,
    SceneTexture,
};

// 줄의 값 칸이다. 값은 MaterialParameterObject의 필드 하나다.
enum class MaterialInstanceCell : uint8 {
    // 칸이 없다. custom primitive data에서 값을 얻는 파라미터와 에셋 클래스가 아직 없는 종류다.
    None,
    Scalar,
    // 커브 atlas의 행이다. 칸은 커브를 보이고 값은 행 번호다.
    Curve,
    // Static Enum의 값이다.
    Number,
    Color,
    // 채널 마스크로 쓰는 Vector다.
    Channel,
    Vector,
    Toggle,
    Mask,
    Texture,
    SparseVolumeTexture,
    VirtualTexture,
    // 글꼴과 페이지다. 글꼴 줄 아래에 두 자식 줄이 있다.
    Font,
    SceneTexture,
};

struct MaterialInstanceRowValue {
    // 인스턴스가 덮는가다. SceneTexture에서는 sceneTexture가 비지 않은 것과 같다.
    bool isOverridden = false;
    // Parameter·VertexInput의 값이다(VertexInput은 numbers[0]이 0 또는 1).
    MaterialParameterValue value;
    // 새 이름이다(SceneTexture만). 비면 원래 이름을 쓴다.
    Name sceneTexture;
};

struct MaterialInstanceRow {
    explicit MaterialInstanceRow(Allocator& allocator) noexcept
        : parameter(allocator), curves(allocator) {
    }

    MaterialInstanceRowKind kind = MaterialInstanceRowKind::Parameter;
    MaterialInstanceCell cell = MaterialInstanceCell::None;
    // Parameter만 쓴다.
    MaterialInstanceParameter parameter;
    // VertexInput의 정점 입력 이름, SceneTexture의 원래 이름이다. SceneTexture에서 None이면
    // 머티리얼이 쓰는 이름의 줄이다.
    Name key;
    // Curve 칸의 atlas가 가진 커브다(행 번호 순).
    Array<AssetId> curves;
    // 지금 값이다. 덮지 않았으면 물려받은 값이다.
    MaterialInstanceRowValue own;
    MaterialParameterValue inherited;
};

// cell의 값을 담는 MaterialParameterObject 필드의 이름이다. None이면 빈다.
StringView MaterialInstanceCellField(MaterialInstanceCell cell) noexcept;

// 두 줄이 같은 것을 가리키는가다. 값은 보지 않는다.
bool SameMaterialInstanceRow(const MaterialInstanceRow& left,
                             const MaterialInstanceRow& right) noexcept;

// 두 줄이 화면에 같은 모습인가다(이름, 묶음, 순서 번호, 칸, 결과에 닿는지). 값은 보지 않는다.
bool LooksLikeMaterialInstanceRow(const MaterialInstanceRow& left,
                                  const MaterialInstanceRow& right) noexcept;

// row에서 두 값이 같은가다.
bool SameMaterialInstanceValue(const MaterialInstanceRow& row, const MaterialInstanceRowValue& left,
                               const MaterialInstanceRowValue& right) noexcept;

// row의 값이 물려받은 것과 다른가다(되돌리기 화살표).
bool DiffersFromParent(const MaterialInstanceRow& row) noexcept;

// row의 지금 값을 object에 보인다.
void ShowMaterialInstanceRow(const MaterialInstanceRow& row,
                             MaterialParameterObject& object) noexcept;

// object의 값을 읽는다. 칸이 다 담지 못하는 값은 row의 지금 값에서 온다: 채널 칸은 채널이 바뀌었을
// 때만 값을 그 채널로 바꾸고, 커브 칸은 atlas에 있는 커브일 때만 행 번호를 바꾼다.
MaterialInstanceRowValue TakeMaterialInstanceRow(const MaterialInstanceRow& row,
                                                 const MaterialParameterObject& object) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
