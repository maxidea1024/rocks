#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontFileInfo.h>
#include <TextLayout/FontTypes.h>

namespace rocks::editor {

// 열린 FontFace 패키지에서 읽은 글꼴 파일이다(EditedFontFiles가 만든다). 바뀌지 않는다.
struct EditedFontFile {
    explicit EditedFontFile(Allocator& allocator) noexcept : faces(allocator) {
    }

    SharedPtr<const text::FontFaceData> data;
    // 하위 face마다 하나다.
    Array<text::FontFaceInfo> faces;
    text::FontFileKind kind = text::FontFileKind::TrueType;
};

} // namespace rocks::editor
