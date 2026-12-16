#pragma once

#include "TextMetadataTestSupport.h"

// 에셋 문구 도구 시험(검사·현황·확정·내보내기·가져오기 — LZ5c3b2)이 나눠 쓰는 도우미다(Assets 원문
// 항목과 Assets 원문·ko 항목을 갖춘 저장소 꼴).
namespace rocks::textassettest {

using texttooltest::CommandScratch;
using namespace rocks::textchecktest;
using namespace rocks::textmetadatatest;

inline constexpr StringView AssetSourceFolder = "Engine/Content/Localization/en/Assets";
inline constexpr StringView AssetKoreanFolder = "Engine/Content/Localization/ko/Assets";
inline constexpr StringView AssetKoreanUi = "Engine/Content/Localization/ko/Assets/UI.json5";
inline constexpr StringView AssetKoreanRoot = "Engine/Content/Localization/ko/Assets/_Root.json5";

inline constexpr StringView MenuAsset = "/Game/UI/Menu 0a000000-0000-0000-0000-000000000001";
inline constexpr StringView HeroAsset = "/Game/Hero 0a000000-0000-0000-0000-000000000002";

// Assets 키(TextId 표준형)다. HeroKey는 _Root, 나머지는 UI 파일이다. HeroKey가 가장 앞서서
// 내보내기의 폴더 순(UI 다음 _Root)이 키 순과 다르다.
inline constexpr StringView MenuKey = "20000000-0000-4000-8000-000000000001";
inline constexpr StringView HintKey = "20000000-0000-4000-8000-000000000002";
inline constexpr StringView QuitKey = "20000000-0000-4000-8000-000000000003";
inline constexpr StringView OptionsKey = "20000000-0000-4000-8000-000000000004";
inline constexpr StringView PlayKey = "20000000-0000-4000-8000-000000000005";
inline constexpr StringView ReviewKey = "20000000-0000-4000-8000-000000000006";
inline constexpr StringView HeroKey = "20000000-0000-4000-8000-000000000000";

// 뒤에 공백이 하나 더 있는 번역문이다(whitespace 경고).
inline constexpr StringView HintSource = "Main help";
inline constexpr StringView HintText = "주 도움말 ";

// 에셋 원문 항목 한 줄이다(text-sync가 쓰는 모양 — source·asset·field).
inline void AppendAssetSource(StringBuilderBase& out, StringView key, StringView source,
                              StringView asset, StringView field) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { source: \"")
        .Append(source)
        .Append("\", asset: \"")
        .Append(asset)
        .Append("\", field: \"")
        .Append(field)
        .Append("\" },\n");
}

// 코드 문구를 모두 확정한 저장소에 Assets 원문 일곱과 ko 항목을 더한다:
//   MenuKey "Main menu" — 확정(UI, field Title)
//   HintKey "Main help" — 확정, whitespace 경고
//   QuitKey "Quit" — 번역 없음(new)
//   OptionsKey "Options" — 확정 전
//   PlayKey "Play" — 낡은 원문 위의 확정(stale)
//   ReviewKey "Review" — 확정했지만 needs-review
//   HeroKey "Hero" — 확정(_Root, 마운트 바로 아래 에셋)
inline void MakeAssetRepository(const CommandScratch& scratch, const String& root) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);

    StringBuilder<4096> uiSource(TextAllocator());
    AppendAssetSource(uiSource, MenuKey, "Main menu", MenuAsset, "Title");
    AppendAssetSource(uiSource, HintKey, HintSource, MenuAsset, "Hint");
    AppendAssetSource(uiSource, QuitKey, "Quit", MenuAsset, "Buttons[2].Label");
    AppendAssetSource(uiSource, OptionsKey, "Options", MenuAsset, "Buttons[1].Label");
    AppendAssetSource(uiSource, PlayKey, "Play", MenuAsset, "Buttons[0].Label");
    AppendAssetSource(uiSource, ReviewKey, "Review", MenuAsset, "Footer");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "UI", uiSource.View());
    StringBuilder<2048> uiKorean(TextAllocator());
    AppendAccepted(uiKorean, MenuKey, "주 메뉴", "Main menu");
    AppendAccepted(uiKorean, HintKey, HintText, HintSource);
    uiKorean.Append("    \"")
        .Append(OptionsKey)
        .Append("\": { text: \"설정\", translatedFrom: \"Options\" },\n");
    AppendAccepted(uiKorean, PlayKey, "시작", "Start");
    uiKorean.Append("    \"")
        .Append(ReviewKey)
        .Append("\": { text: \"검토\", translatedFrom: \"Review\", state: \"needs-review\", "
                "accepted: \"")
        .Append(TextAcceptanceHash("검토").View())
        .Append("\" },\n");
    WriteMetaFile(scratch, AssetKoreanFolder, "ko", "UI", uiKorean.View());

    StringBuilder<512> rootSource(TextAllocator());
    AppendAssetSource(rootSource, HeroKey, "Hero", HeroAsset, "DisplayName");
    WriteMetaFile(scratch, AssetSourceFolder, "en", "_Root", rootSource.View());
    StringBuilder<512> rootKorean(TextAllocator());
    AppendAccepted(rootKorean, HeroKey, "영웅", "Hero");
    WriteMetaFile(scratch, AssetKoreanFolder, "ko", "_Root", rootKorean.View());
}

} // namespace rocks::textassettest
