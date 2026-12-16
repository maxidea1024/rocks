#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>

namespace rocks::reflection_fixture {

// 지역화 LZ5c3c 에셋 문구 모으기 fixture다(Docs/Design/Localization 7.3절 "LZ5c3c 구현 규칙").
// GatherTextHolder는 Text가 놓일 수 있는 자리(필드·Array 원소·정적 배열 원소·String·enum 키 Map
// 값·struct 멤버·struct 원소 배열·Optional<struct>·InstancedStruct 안)와 모으지 않는
// EditorOnly(필드·그 안 struct 멤버·원소)·Transient 필드를 담는다(AssetTextGatherTests).
ROCKS_ENUM()
enum class GatherSide : uint8 {
    Left = 1,
    Right = 2
};

ROCKS_STRUCT()
struct GatherCaption {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Text caption;
    ROCKS_PROPERTY() uint32 order = 0;
};

ROCKS_CLASS()
struct GatherTextHolder final : Object {
    ROCKS_GENERATED_BODY()

    explicit GatherTextHolder(Allocator& allocator) noexcept
        : lines(allocator), byName(allocator), bySide(allocator), entries(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          editorLines(allocator)
#endif
    {
    }

    ROCKS_PROPERTY() Text title;
    ROCKS_PROPERTY() Array<Text> lines;
    ROCKS_PROPERTY() Text fixed[2];
    ROCKS_PROPERTY() OrderedMap<String, Text> byName;
    ROCKS_PROPERTY() OrderedMap<GatherSide, GatherCaption> bySide;
    ROCKS_PROPERTY() Array<GatherCaption> entries;
    ROCKS_PROPERTY() Optional<GatherCaption> maybe;
    ROCKS_PROPERTY() InstancedStruct<> slot;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) Text editorNote;
    ROCKS_PROPERTY(EditorOnly) GatherCaption editorCaption;
    ROCKS_PROPERTY(EditorOnly) Array<Text> editorLines;
#endif
    ROCKS_PROPERTY(Transient) Text scratch;
};

} // namespace rocks::reflection_fixture
