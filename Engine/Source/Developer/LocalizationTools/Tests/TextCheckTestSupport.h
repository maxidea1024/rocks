#pragma once

#include "TextToolTestSupport.h"

#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <TextCatalog/CatalogFiles.h>

#include <stdio.h>

// text-check 시험이 나눠 쓰는 도우미다(명령 부르기, text-sync로 맞추기, 언어 파일 쓰기, 작은 저장소
// 꼴).
namespace rocks::textchecktest {

using texttooltest::CapturedOutput;
using texttooltest::CommandScratch;

inline constexpr StringView SyncDate = "--date=2026-12-15";

// text-check를 부르고 종료 코드를 돌려준다.
inline int32 RunCheck(Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextCheckCommand(nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 출력을 보여 준다(golden 실패를 읽기 쉽게).
inline void Show(const CapturedOutput& captured) {
    printf("--- out\n%.*s--- err\n%.*s", static_cast<int>(captured.out.View().ByteCount()),
           captured.out.View().Data(), static_cast<int>(captured.err.View().ByteCount()),
           captured.err.View().Data());
}

// text-sync로 번역 파일을 코드에 맞춘다(번역 파일의 모양을 도구 출력과 같게 한다).
inline void Sync(const String& root) {
    const StringView args[] = {root.View(), SyncDate};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextSyncCommand(nullptr, Span<const StringView>(args), output);
    CHECK(ran);
    CHECK(ran && ran.Value() == TextSyncCommandSuccess);
    if (!ran || ran.Value() != TextSyncCommandSuccess) {
        Show(captured);
    }
}

// 확정한 언어 항목 한 줄이다.
inline void AppendAccepted(StringBuilderBase& out, StringView key, StringView text,
                           StringView from) {
    out.Append("    \"")
        .Append(key)
        .Append("\": { text: \"")
        .Append(text)
        .Append("\", translatedFrom: \"")
        .Append(from)
        .Append("\", state: \"translated\", accepted: \"")
        .Append(TextAcceptanceHash(text).View())
        .Append("\" },\n");
}

// 엔진 ko 언어 파일을 쓴다.
inline void WriteKorean(const CommandScratch& scratch, StringView domain, StringView entries) {
    StringBuilder<256> path(TextAllocator());
    path.Append("Engine/Content/Localization/ko/").Append(domain).Append(".json5");
    StringBuilder<1024> file(TextAllocator());
    file.Append("{\n  format: 1,\n  culture: \"ko\",\n  domain: \"")
        .Append(domain)
        .Append("\",\n  texts: {\n")
        .Append(entries)
        .Append("  },\n}\n");
    CHECK(path.Status());
    CHECK(file.Status());
    scratch.Write(path.View(), file.View());
}

// 파일 끝에 줄 하나를 더한다(손 편집).
inline void AppendLine(const CommandScratch& scratch, StringView relative, StringView line) {
    String bytes = scratch.Read(relative);
    CHECK(bytes.TryAppend(line));
    scratch.Write(relative, bytes.View());
}

// 엔진 모듈 둘(Alpha, CommonText 키를 가진 Ui)과 ko 폴더가 있는 저장소 꼴이다.
inline void MakeCleanRepository(const CommandScratch& scratch) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Content/Localization/ko");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello {Name}\");\n"
                  "auto b = Loc(\"Alpha.Bye\", \"Bye\");\n");
    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp",
                  "auto o = Loc(\"Common.Ok\", \"OK\");\n");
}

} // namespace rocks::textchecktest
