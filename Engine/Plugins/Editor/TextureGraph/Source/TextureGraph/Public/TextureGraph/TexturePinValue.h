#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

// 텍스처 그래프 문서의 입력 핀 값이다(Docs/Design/TextureGraph.ko.md 4.3절). 이 struct의 독립
// Record 바이트가 노드의 inputDefaults에 들어간다.
namespace rocks::texturegraph {

// 입력 핀 하나의 값이다. 핀 형식이 쓰는 칸만 뜻이 있다: Image·Color는 x·y·z·w(선형 RGBA), Float는
// x, Vector2는 x·y, Integer·Enum은 integerValue, Text는 textValue, Texture는 textureAsset이다.
ROCKS_STRUCT()
struct TexturePinValue {
    ROCKS_GENERATED_BODY()

    explicit TexturePinValue(Allocator& allocator) noexcept : textValue(allocator) {
    }

    ROCKS_PROPERTY() float x = 0.0f;
    ROCKS_PROPERTY() float y = 0.0f;
    ROCKS_PROPERTY() float z = 0.0f;
    ROCKS_PROPERTY() float w = 0.0f;
    ROCKS_PROPERTY() int32 integerValue = 0;
    ROCKS_PROPERTY() String textValue;
    ROCKS_PROPERTY() AssetId textureAsset {};
};

} // namespace rocks::texturegraph
