#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Font/CompositeFontDesc.h>
#include <Font/FontEnums.h>
#include <Font/PrebakedFontData.h>
#include <Font/PrebakedFontImportOptions.h>
#include <Meta/Annotations.h>

namespace rocks {

// 글자를 그릴 때 고르는 글꼴이다(Docs/Design/Font 4.3절, UE 5.8 UFont). 종류가 둘이다.
// - OnDemand: FontFace 여럿을 이름, 문자 구간, 언어로 엮은 조합 글꼴이다. 글자를 필요할 때 그린다.
// - Prebaked: 글자를 미리 그려 둔 페이지 텍스처와 문자 표다.
//
// 사용 예(face 하나짜리 글꼴 — 에디터 Registry에서):
//   auto& entries = font.compositeFont.defaultTypeface.entries;
//   const usize index = registry.AddElement(access, handle, entries).Value();
//   entries[index].name = names.TryIntern("Regular").Value();
//   (void)registry.SetElementReference(access, handle, entries, index, entries[index].face, face);
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_FONT_API Font final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit Font(Allocator& allocator) noexcept
        : compositeFont(allocator), prebaked(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          importOptions(allocator)
#endif
    {
    }

    // UE의 enum 0번은 Offline이지만 새 글꼴을 만드는 UFontFactory가 Runtime으로 둔다. 그 값이다.
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Font Type",
                   Help = "On Demand draws glyphs from font faces when they are needed. Prebaked "
                          "uses page textures made at import.")
    FontCacheType cacheType = FontCacheType::OnDemand;

    // --- OnDemand ---

    ROCKS_PROPERTY(Edit, Category = "On Demand Font", Advanced,
                   ShowIf = "cacheType == FontCacheType::OnDemand",
                   Help = "Default Style ignores the composite font below and uses the default "
                          "font of the engine.")
    FontRuntimeSource runtimeSource = FontRuntimeSource::Asset;
    ROCKS_PROPERTY(Edit, Category = "On Demand Font",
                   ShowIf = "cacheType == FontCacheType::OnDemand")
    CompositeFontDesc compositeFont;
    ROCKS_PROPERTY(Edit, Category = "On Demand Font", Min = 1, Max = 1000,
                   ShowIf = "cacheType == FontCacheType::OnDemand",
                   Help = "Size used by canvas text that doesn't give one.")
    int32 defaultSize = 9;
    ROCKS_PROPERTY(Edit, Category = "On Demand Font",
                   ShowIf = "cacheType == FontCacheType::OnDemand",
                   Help = "Typeface used by canvas text that doesn't give one.")
    Name defaultTypeface;

    // --- Prebaked ---

    ROCKS_PROPERTY(Edit, Category = "Prebaked Font",
                   ShowIf = "cacheType == FontCacheType::Prebaked")
    PrebakedFontData prebaked;
    ROCKS_PROPERTY(Edit, Category = "Prebaked Font", Min = 0, ExclusiveMin,
                   ShowIf = "cacheType == FontCacheType::Prebaked")
    float scalingFactor = 1.0f;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Prebaked Font",
                   ShowIf = "cacheType == FontCacheType::Prebaked")
    PrebakedFontImportOptions importOptions;
#endif
};

} // namespace rocks
