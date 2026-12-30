#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Font/FontAssetProvider.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct CompositeFontDesc;
struct TypefaceDesc;

// Font 하나를 ResolvedFontSpec으로 옮긴다(FontAssetProvider::Resolve의 본체). AssetManager::With
// 안에서 한 번 쓴다.
class FontSpecBuilder {
public:
    // dependencies는 font가 직접 기대는 에셋의 lease다.
    FontSpecBuilder(Allocator& allocator, FontAssetProvider& provider, const AssetLease& font,
                    Span<const AssetLease> dependencies, ResolvedFontSpec& out) noexcept;

    Result<void> Build(ObjectHandle font) noexcept;

private:
    // 잘못이 있으면 모두 로그로 남기고 InvalidArgument다.
    Result<void> CheckFont(ObjectHandle font) noexcept;
    Result<void> CheckFace(ObjectHandle face, AssetId asset) noexcept;

    Result<void> AddComposite(const CompositeFontDesc& composite) noexcept;
    // 배열이 다시 잡히지 않게 쓸 만큼 미리 잡는다(앞의 원소를 가리키는 Span을 이미 만들었다).
    Result<void> Reserve(const CompositeFontDesc& composite) noexcept;
    Result<void> AddSubTypeface(ObjectHandle subTypeface) noexcept;
    Result<Span<const text::CompositeTypefaceEntry>>
    AddTypeface(const TypefaceDesc& typeface) noexcept;
    Result<text::FontFaceDesc> DescribeFace(ObjectHandle face, int32 subFaceIndex) noexcept;
    // name의 글을 out이 소유한다. None은 빈 글이다.
    Result<StringView> AddName(Name name) noexcept;
    // face를 담은 패키지의 lease다. 다음 호출까지 유효하다.
    Result<const AssetLease*> FindLease(ObjectHandle face) noexcept;

    Allocator& allocator_;
    FontAssetProvider& provider_;
    ObjectRegistry& registry_;
    const AssetLease& font_;
    Span<const AssetLease> dependencies_;
    // 로드한 뒤 글꼴에 넣은 face의 패키지다(글꼴의 의존 목록에 없다).
    Array<AssetLease> added_;
    ResolvedFontSpec& out_;
    bool useLineOverrides_ = true;
};

} // namespace rocks
