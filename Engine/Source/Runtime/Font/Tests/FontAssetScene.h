#pragma once

#include "../../AssetRuntime/Tests/AssetTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontModule.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontValidation.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 글꼴 에셋을 만드는 시험의 환경이다(Docs/Design/Font 10장 FV8).
namespace rocks::font_test {

// 에디터 패키지 셋을 만든다: face 하나, 페이지 텍스처 하나, 그것들을 가리킬 글꼴 하나다. 글꼴은
// 기본값 그대로다. ready가 거짓이면 준비가 실패했다.
struct FontAssetScene {
    static constexpr uint64 FacePackage = 0x0f01;
    static constexpr uint64 PagePackage = 0x0f02;
    static constexpr uint64 FontPackage = 0x0f03;

    FontAssetScene() noexcept;

    Font& EditFont() noexcept {
        return *asset_test::Pointer<Font>(Registry(), font);
    }

    FontFace& EditFace() noexcept {
        return *asset_test::Pointer<FontFace>(Registry(), face);
    }

    FontSubTypeface& EditSub(ObjectHandle subTypeface) noexcept {
        return *asset_test::Pointer<FontSubTypeface>(Registry(), subTypeface);
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    Name Intern(StringView text) noexcept;

    // 대표 에셋이 type인 빈 에디터 패키지를 하나 더 만든다. 실패하면 거짓이다.
    bool AddPackage(uint64 package, TypeId type, RootRef<Object>& root,
                    ObjectHandle& asset) noexcept;

    // owner(타입 Owner) 안의 typeface 끝에 entry를 더한다. target이 null이면 face를 비워 둔다.
    template <class Owner>
    void AddEntry(ObjectHandle owner, TypefaceDesc& typeface, StringView name, ObjectHandle target,
                  int32 subFaceIndex = 0) noexcept {
        ObjectRegistry& registry = Registry();
        const Name token = Intern(name);
        ready = ready && asset_test::WithBorrow<Owner>(registry, owner, [&](Owner&) noexcept {
                    auto index =
                        registry.AddElement(registry.OwnerAccess(), owner, typeface.entries);
                    if (!index) {
                        return false;
                    }

                    TypefaceEntryDesc& entry = typeface.entries[index.Value()];
                    entry.name = token;
                    entry.subFaceIndex = subFaceIndex;
                    return registry
                        .SetElementReference(registry.OwnerAccess(), owner, typeface.entries,
                                             index.Value(), entry.face, target)
                        .IsOk();
                });
    }

    void AddDefaultEntry(StringView name, int32 subFaceIndex = 0) noexcept {
        AddEntry<Font>(font, EditFont().compositeFont.defaultTypeface, name, face, subFaceIndex);
    }

    // 글꼴에 빈 보조 typeface를 더한다.
    ObjectHandle AddSub(StringView name) noexcept;

    // 글꼴에 width × height로 구운 페이지를 더한다. target은 null도 된다. 원본의 해시는 비워 둔다.
    void AddPage(ObjectHandle target, int32 width = 64, int32 height = 64) noexcept;

    // 글꼴의 잘못들이다.
    Array<FontIssue> Issues() noexcept;

    asset_test::AssetEnv env;
    bool ready = false;
    RootRef<Object> packages[3];
    ObjectHandle face{};
    ObjectHandle page{};
    ObjectHandle font{};
};

} // namespace rocks::font_test
