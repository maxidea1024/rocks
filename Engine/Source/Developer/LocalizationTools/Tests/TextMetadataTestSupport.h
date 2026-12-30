#pragma once

#include "TextCheckTestSupport.h"

// 메타데이터 도구 시험(검사·현황·확정 — LZ5a2c1, 내보내기·가져오기 — LZ5a2c2)이 나눠 쓰는
// 도우미다(Meta 파일 쓰기와 Meta 원문·ko 항목을 갖춘 저장소 꼴).
namespace rocks::textmetadatatest {

using texttooltest::CommandScratch;
using namespace rocks::textchecktest;

inline constexpr StringView MetaSourceFolder = "Engine/Content/Localization/en/Meta";
inline constexpr StringView MetaKoreanFolder = "Engine/Content/Localization/ko/Meta";
inline constexpr StringView MetaKoreanAnimation =
    "Engine/Content/Localization/ko/Meta/Animation.json5";
inline constexpr StringView MetaKoreanLighting =
    "Engine/Content/Localization/ko/Meta/Lighting.json5";

// Meta 키(TextId 표준형)다. LoopKey는 Animation, 나머지는 Lighting 파일이다.
inline constexpr StringView LoopKey = "0a000000-0000-4000-8000-000000000001";
inline constexpr StringView LightKey = "10000000-0000-4000-8000-000000000001";
inline constexpr StringView HelpKey = "10000000-0000-4000-8000-000000000002";
inline constexpr StringView RadiusKey = "10000000-0000-4000-8000-000000000003";
inline constexpr StringView SpeedKey = "10000000-0000-4000-8000-000000000004";
inline constexpr StringView IntensityKey = "10000000-0000-4000-8000-000000000005";

// 서식이 아닌 도움말 원문이다(`{Count}`도 글자 — 단어 넷).
inline constexpr StringView HelpSource = "Uses {Count} or none";
// 뒤에 공백이 하나 더 있는 번역문이다(whitespace 경고 — `{Count}`가 없어도 발견이 아니다).
inline constexpr StringView HelpText = "개수 또는 없음 ";

// Meta 파일 하나를 쓴다(folder 아래 <domain>.json5).
inline void WriteMetaFile(const CommandScratch& scratch, StringView folder, StringView culture,
                          StringView domain, StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append(folder).Append("/").Append(domain).Append(".json5");
    StringBuilder<2048> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"")
        .Append(culture)
        .Append("\",\n  domain: \"")
        .Append(domain)
        .Append("\",\n  texts: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

// 메타데이터 원문 항목 한 줄이다(text-sync가 리플렉션에서 쓰는 모양 — source·context).
inline void AppendMetaSource(StringBuilderBase& out, StringView key, StringView source,
                             StringView context) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { source: \"")
        .Append(source)
        .Append("\", context: \"")
        .Append(context)
        .Append("\" },\n");
}

// 코드 문구는 모두 확정했다(codeUnaccepted면 Alpha.Bye만 확정 전). Meta는 원문 여섯과 ko 항목:
//   LoopKey "Loop" — 확정(Animation 파일)
//   LightKey "Light brightness" — 확정했지만 needs-review
//   HelpKey "Uses {Count} or none" — 확정, whitespace 경고
//   RadiusKey "Radius" — 번역 없음(new)
//   SpeedKey "Speed" — 확정 전
//   IntensityKey "Intensity" — 낡은 원문 위의 확정(stale)
inline void MakeMetaRepository(const CommandScratch& scratch, const String& root,
                               bool codeUnaccepted = false) {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    AppendAccepted(alpha, "Alpha.Hello", "안녕 {Name}", "Hello {Name}");
    if (codeUnaccepted) {
        alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\" },\n");
    } else {
        AppendAccepted(alpha, "Alpha.Bye", "잘 가", "Bye");
    }

    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<512> ui(TextAllocator());
    AppendAccepted(ui, "Common.Ok", "확인", "OK");
    WriteKorean(scratch, "Ui", ui.View());
    Sync(root);

    StringBuilder<512> animationSource(TextAllocator());
    AppendMetaSource(animationSource, LoopKey, "Loop", "AnimationClip.loop.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Animation", animationSource.View());
    StringBuilder<512> animation(TextAllocator());
    AppendAccepted(animation, LoopKey, "반복", "Loop");
    WriteMetaFile(scratch, MetaKoreanFolder, "ko", "Animation", animation.View());

    StringBuilder<2048> lightingSource(TextAllocator());
    AppendMetaSource(lightingSource, LightKey, "Light brightness", "Light.intensity.DisplayName");
    AppendMetaSource(lightingSource, HelpKey, HelpSource, "Light.intensity.Help");
    AppendMetaSource(lightingSource, RadiusKey, "Radius", "Light.radius.DisplayName");
    AppendMetaSource(lightingSource, SpeedKey, "Speed", "Light.speed.DisplayName");
    AppendMetaSource(lightingSource, IntensityKey, "Intensity", "Light.power.DisplayName");
    WriteMetaFile(scratch, MetaSourceFolder, "en", "Lighting", lightingSource.View());

    StringBuilder<2048> lighting(TextAllocator());
    lighting.Append("    \"")
        .Append(LightKey)
        .Append("\": { text: \"빛 밝기\", translatedFrom: \"Light brightness\", state: "
                "\"needs-review\", accepted: \"")
        .Append(TextAcceptanceHash("빛 밝기").View())
        .Append("\" },\n");
    AppendAccepted(lighting, HelpKey, HelpText, HelpSource);
    lighting.Append("    \"").Append(RadiusKey).Append("\": { state: \"new\" },\n");
    lighting.Append("    \"").Append(SpeedKey).Append(
        "\": { text: \"속도\", translatedFrom: \"Speed\" },\n");
    AppendAccepted(lighting, IntensityKey, "세기", "Old intensity");
    WriteMetaFile(scratch, MetaKoreanFolder, "ko", "Lighting", lighting.View());
}

} // namespace rocks::textmetadatatest
