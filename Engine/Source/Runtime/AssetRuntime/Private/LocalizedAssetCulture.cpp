#include <AssetRuntime/LocalizedAssetCulture.h>

#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>

// 언어별 에셋 판의 언어 이름 규칙이다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙"·"LZ5d2a
// 구현 규칙").
namespace rocks {

LocalizedCultureFolder CheckLocalizedAssetCulture(StringView folder) noexcept {
    auto tag = CultureTag::Parse(folder);
    if (!tag) {
        return LocalizedCultureFolder::NotCulture;
    }

    // 판정은 정규화한 태그로 먼저 한다 — NotNormalized는 고치면 Valid가 될 폴더에만 낸다(고친 뒤
    // 또 다른 오류가 나지 않게).
    if (IsPseudoCulture(tag.Value())) {
        return LocalizedCultureFolder::Pseudo;
    }

    if (tag.Value().View() == SourceTextCulture) {
        return LocalizedCultureFolder::SourceCulture;
    }

    if (auto match = CultureMatchForm(tag.Value()); !match) {
        // 확장형이 길이 상한을 넘는 긴 태그(CapacityExceeded)는 언어 폴더로 쓸 수 없는 태그다.
        return match.Error() == ErrorCode::Unsupported ? LocalizedCultureFolder::UnknownLanguage
                                                       : LocalizedCultureFolder::NotCulture;
    }

    if (tag.Value().View() != folder) {
        return LocalizedCultureFolder::NotNormalized;
    }

    return LocalizedCultureFolder::Valid;
}

const char* LocalizedCultureFolderName(LocalizedCultureFolder value) noexcept {
    switch (value) {
    case LocalizedCultureFolder::Valid:
        return "Valid";
    case LocalizedCultureFolder::NotNormalized:
        return "NotNormalized";
    case LocalizedCultureFolder::NotCulture:
        return "NotCulture";
    case LocalizedCultureFolder::SourceCulture:
        return "SourceCulture";
    case LocalizedCultureFolder::Pseudo:
        return "Pseudo";
    case LocalizedCultureFolder::UnknownLanguage:
        return "UnknownLanguage";
    }

    return "Unknown";
}

} // namespace rocks
