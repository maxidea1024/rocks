#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRow.h"

#include <EditorMaterial/MaterialParameterObject.h>

namespace rocks::editor {

namespace {

using material::ChannelMaskParameterColor;

// 채널 마스크 값의 채널이다. UE처럼 0보다 큰 첫 채널이고 없으면 Alpha다.
ChannelMaskParameterColor ChannelOf(const MaterialParameterValue& value) noexcept {
    constexpr ChannelMaskParameterColor channels[] = {ChannelMaskParameterColor::Red,
                                                      ChannelMaskParameterColor::Green,
                                                      ChannelMaskParameterColor::Blue};
    for (usize index = 0; index < sizeof(channels) / sizeof(channels[0]); ++index) {
        if (value.numbers[index] > 0.0) {
            return channels[index];
        }
    }

    return ChannelMaskParameterColor::Alpha;
}

// 행 번호의 커브다. 번호가 atlas의 행이 아니면 null이다.
AssetId CurveAt(const MaterialInstanceRow& row, double number) noexcept {
    if (!(number >= 0.0 && number < static_cast<double>(row.curves.Size()))) {
        return AssetId{};
    }

    return row.curves[static_cast<usize>(number)];
}

usize CurveRowOf(const MaterialInstanceRow& row, AssetId curve) noexcept {
    for (usize index = 0; index < row.curves.Size(); ++index) {
        if (!curve.IsNull() && row.curves[index] == curve) {
            return index;
        }
    }

    return IndexNone;
}

bool SameTexts(const Array<String>& left, const Array<String>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].View() != right[index].View()) {
            return false;
        }
    }

    return true;
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

StringView MaterialInstanceCellField(MaterialInstanceCell cell) noexcept {
    switch (cell) {
    case MaterialInstanceCell::None:
        break;
    case MaterialInstanceCell::Scalar:
        return "scalar";
    case MaterialInstanceCell::Curve:
        return "curve";
    case MaterialInstanceCell::Number:
        return "number";
    case MaterialInstanceCell::Color:
        return "color";
    case MaterialInstanceCell::Channel:
        return "channel";
    case MaterialInstanceCell::Vector:
        return "vector";
    case MaterialInstanceCell::Toggle:
        return "toggle";
    case MaterialInstanceCell::Mask:
        return "mask";
    case MaterialInstanceCell::Texture:
        return "texture";
    case MaterialInstanceCell::SparseVolumeTexture:
        return "sparseVolumeTexture";
    case MaterialInstanceCell::VirtualTexture:
        return "virtualTexture";
    case MaterialInstanceCell::Font:
        return "font";
    case MaterialInstanceCell::SceneTexture:
        return "sceneTexture";
    }

    return {};
}

bool SameMaterialInstanceRow(const MaterialInstanceRow& left,
                             const MaterialInstanceRow& right) noexcept {
    if (left.kind != right.kind) {
        return false;
    }

    return left.kind == MaterialInstanceRowKind::Parameter
               ? left.parameter.type == right.parameter.type &&
                     material::CompareParameterKeys(left.parameter.key, right.parameter.key) == 0
               : left.key == right.key;
}

bool LooksLikeMaterialInstanceRow(const MaterialInstanceRow& left,
                                  const MaterialInstanceRow& right) noexcept {
    if (!SameMaterialInstanceRow(left, right) || left.cell != right.cell ||
        left.curves.Size() != right.curves.Size()) {
        return false;
    }

    for (usize index = 0; index < left.curves.Size(); ++index) {
        if (!(left.curves[index] == right.curves[index])) {
            return false;
        }
    }

    // 속성 Record에 슬라이더 범위와 채널 이름, 설명이 있다.
    return left.parameter.name.View() == right.parameter.name.View() &&
           left.parameter.group.View() == right.parameter.group.View() &&
           left.parameter.sortPriority == right.parameter.sortPriority &&
           left.parameter.isVisible == right.parameter.isVisible &&
           left.parameter.usesPrimitiveData == right.parameter.usesPrimitiveData &&
           SameTexts(left.parameter.calls, right.parameter.calls) &&
           SameBytes(left.parameter.properties, right.parameter.properties);
}

bool SameMaterialInstanceValue(const MaterialInstanceRow& row, const MaterialInstanceRowValue& left,
                               const MaterialInstanceRowValue& right) noexcept {
    if (left.isOverridden != right.isOverridden) {
        return false;
    }

    switch (row.kind) {
    case MaterialInstanceRowKind::Parameter:
        return SameMaterialParameterValues(row.parameter.type, left.value, right.value);
    case MaterialInstanceRowKind::VertexInput:
        return left.value.numbers[0] == right.value.numbers[0];
    case MaterialInstanceRowKind::SceneTexture:
        return left.sceneTexture == right.sceneTexture;
    }

    return true;
}

bool DiffersFromParent(const MaterialInstanceRow& row) noexcept {
    MaterialInstanceRowValue parent;
    parent.isOverridden = row.own.isOverridden;
    parent.value = row.inherited;
    return row.own.isOverridden && !SameMaterialInstanceValue(row, row.own, parent);
}

void ShowMaterialInstanceRow(const MaterialInstanceRow& row,
                             MaterialParameterObject& object) noexcept {
    const double (&numbers)[material::MaterialParameterComponents] = row.own.value.numbers;
    object.isOverridden = row.own.isOverridden;
    switch (row.cell) {
    case MaterialInstanceCell::None:
        break;
    case MaterialInstanceCell::Scalar:
        object.scalar = static_cast<float>(numbers[0]);
        break;
    case MaterialInstanceCell::Curve:
        object.scalar = static_cast<float>(numbers[0]);
        object.curve = {};
        object.curve.assetId = CurveAt(row, numbers[0]);
        break;
    case MaterialInstanceCell::Number:
        object.number = static_cast<int32>(numbers[0]);
        break;
    case MaterialInstanceCell::Color:
        object.color = LinearColor(static_cast<float>(numbers[0]), static_cast<float>(numbers[1]),
                                   static_cast<float>(numbers[2]), static_cast<float>(numbers[3]));
        break;
    case MaterialInstanceCell::Channel:
        object.channel = ChannelOf(row.own.value);
        break;
    case MaterialInstanceCell::Vector:
        object.vector = Vec4d(numbers[0], numbers[1], numbers[2], numbers[3]);
        break;
    case MaterialInstanceCell::Toggle:
        object.toggle = numbers[0] != 0.0;
        break;
    case MaterialInstanceCell::Mask:
        object.mask.r = numbers[0] != 0.0;
        object.mask.g = numbers[1] != 0.0;
        object.mask.b = numbers[2] != 0.0;
        object.mask.a = numbers[3] != 0.0;
        break;
    case MaterialInstanceCell::Texture:
        object.texture = {};
        object.texture.assetId = AssetId{row.own.value.asset};
        break;
    case MaterialInstanceCell::SparseVolumeTexture:
        object.sparseVolumeTexture = {};
        object.sparseVolumeTexture.assetId = AssetId{row.own.value.asset};
        break;
    case MaterialInstanceCell::VirtualTexture:
        object.virtualTexture = {};
        object.virtualTexture.assetId = AssetId{row.own.value.asset};
        break;
    case MaterialInstanceCell::Font:
        object.font = {};
        object.font.font.assetId = AssetId{row.own.value.asset};
        object.font.page = row.own.value.fontPage;
        break;
    case MaterialInstanceCell::SceneTexture:
        object.sceneTexture = row.own.sceneTexture;
        break;
    }
}

MaterialInstanceRowValue TakeMaterialInstanceRow(const MaterialInstanceRow& row,
                                                 const MaterialParameterObject& object) noexcept {
    MaterialInstanceRowValue out = row.own;
    out.isOverridden = object.isOverridden;
    double (&numbers)[material::MaterialParameterComponents] = out.value.numbers;
    const auto store = [&numbers](double x, double y, double z, double w) noexcept {
        numbers[0] = x;
        numbers[1] = y;
        numbers[2] = z;
        numbers[3] = w;
    };
    switch (row.cell) {
    case MaterialInstanceCell::None:
        break;
    case MaterialInstanceCell::Scalar:
        numbers[0] = object.scalar;
        break;
    case MaterialInstanceCell::Curve:
        // 고르지 않았으면 번호를 그대로 둔다. 같은 커브가 두 행에 있거나 번호가 정수가 아닐 수
        // 있다.
        if (object.curve.assetId == CurveAt(row, numbers[0])) {
            break;
        }

        if (const usize index = CurveRowOf(row, object.curve.assetId); index != IndexNone) {
            numbers[0] = static_cast<double>(index);
        }

        break;
    case MaterialInstanceCell::Number:
        numbers[0] = object.number;
        break;
    case MaterialInstanceCell::Color:
        store(object.color.r, object.color.g, object.color.b, object.color.a);
        break;
    case MaterialInstanceCell::Channel:
        if (object.channel != ChannelOf(row.own.value)) {
            store(object.channel == ChannelMaskParameterColor::Red ? 1.0 : 0.0,
                  object.channel == ChannelMaskParameterColor::Green ? 1.0 : 0.0,
                  object.channel == ChannelMaskParameterColor::Blue ? 1.0 : 0.0,
                  object.channel == ChannelMaskParameterColor::Alpha ? 1.0 : 0.0);
        }

        break;
    case MaterialInstanceCell::Vector:
        store(object.vector.x, object.vector.y, object.vector.z, object.vector.w);
        break;
    case MaterialInstanceCell::Toggle:
        numbers[0] = object.toggle ? 1.0 : 0.0;
        break;
    case MaterialInstanceCell::Mask:
        store(object.mask.r ? 1.0 : 0.0, object.mask.g ? 1.0 : 0.0, object.mask.b ? 1.0 : 0.0,
              object.mask.a ? 1.0 : 0.0);
        break;
    case MaterialInstanceCell::Texture:
        out.value.asset = object.texture.assetId.value;
        break;
    case MaterialInstanceCell::SparseVolumeTexture:
        out.value.asset = object.sparseVolumeTexture.assetId.value;
        break;
    case MaterialInstanceCell::VirtualTexture:
        out.value.asset = object.virtualTexture.assetId.value;
        break;
    case MaterialInstanceCell::Font:
        out.value.asset = object.font.font.assetId.value;
        out.value.fontPage = object.font.page;
        break;
    case MaterialInstanceCell::SceneTexture:
        // 원래 이름을 그대로 쓰면 덮지 않은 것과 같다(UE CopyToSourceInstance).
        out.sceneTexture = object.sceneTexture == row.key ? Name{} : object.sceneTexture;
        out.isOverridden = !out.sceneTexture.IsNone();
        break;
    }

    return out;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
