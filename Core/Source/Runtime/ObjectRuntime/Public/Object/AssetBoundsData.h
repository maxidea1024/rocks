#pragma once

namespace rocks {

// 에셋을 읽기 전에 Component의 크기를 셈할 값의 사본이다(Docs/Design/WorldStreaming 2.5.1절).
// 크기가 에셋마다 상자 하나로 정해지지 않는 타입이 파생한다: 글꼴은 놓는 글에 따라 크기가 다르다.
// 에셋 객체를 가리키지 않아야 한다. 읽은 쪽이 패키지를 닫은 뒤에도 쓴다.
//
// 만드는 쪽은 AssetBoundsDataHook(AssetRuntime), 받는 쪽은 ComponentAssetBoundsSource(World)다.
// 어느 파생인지는 에셋의 타입이 정하므로 받는 쪽은 바로 바꿔 읽는다.
//
// 사용 예:
//   struct FontBoundsData final : AssetBoundsData { PrebakedFontMetrics metrics; };
//   ...
//   const auto* font = static_cast<const FontBoundsData*>(source.FindData(asset, fontType));
struct AssetBoundsData {
    virtual ~AssetBoundsData() = default;
};

} // namespace rocks
