#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class NodePropertyReader;
class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::editor {

inline constexpr usize MaterialNodeValueChannels = 4;

// 노드가 값을 담는 모양이다.
enum class MaterialNodeValueForm : uint8 {
    // 옮길 값이 없다.
    None,
    // float 필드들이다.
    Floats,
    // bool 필드들이다.
    Bools,
    // LinearColor 필드 하나다.
    Color,
    // Vec4d 필드 하나다.
    Doubles,
    // Vec4 필드 하나다.
    Vector
};

// 값의 모양과 필드 이름이다. Color, Doubles, Vector는 첫 이름만 쓴다.
struct MaterialNodeValueFields {
    MaterialNodeValueForm form = MaterialNodeValueForm::None;
    StringView fields[MaterialNodeValueChannels] = {};
    // 넷째 값이 뜻이 없다(Constant3).
    bool ignoresAlpha = false;
};

// 색을 담는 노드의 필드다.
inline constexpr MaterialNodeValueFields MaterialConstant3Color{
    MaterialNodeValueForm::Color, {"constant"}, true};
inline constexpr MaterialNodeValueFields MaterialConstant4Color{MaterialNodeValueForm::Color,
                                                                {"constant"}};
inline constexpr MaterialNodeValueFields MaterialVectorParameterColor{MaterialNodeValueForm::Color,
                                                                      {"defaultValue"}};

struct MaterialNodeValue {
    // 없는 칸의 값이다(UE FLinearColor(R, G, 0) — a는 1).
    double channels[MaterialNodeValueChannels] = {0.0, 0.0, 0.0, 1.0};
};

// 노드 속성에서 shape의 값을 읽는다. 기록되지 않은 칸은 0이다. 오류: 필드가 없거나 형이 다름
// NotFound·TypeMismatch, 깨진 byte CorruptData.
Result<void> ReadMaterialNodeValue(nodegraph::NodePropertyReader& reader,
                                   const MaterialNodeValueFields& shape,
                                   MaterialNodeValue& out) noexcept;

// value를 shape의 필드에 쓴다. 그 밖의 필드는 부르는 쪽이 쓴다.
//
// 사용 예:
//   NodePropertyWriter writer(allocator, definition.propertiesSchema());
//   (void)WriteMaterialNodeValue(allocator, writer, MaterialConstant4Color, value);
//   (void)writer.CopyFieldsExcept(reader, Span<const StringView>(MaterialConstant4Color.fields,
//   1));
Result<void> WriteMaterialNodeValue(Allocator& allocator, nodegraph::NodePropertyWriter& writer,
                                    const MaterialNodeValueFields& shape,
                                    const MaterialNodeValue& value) noexcept;

} // namespace rocks::editor
