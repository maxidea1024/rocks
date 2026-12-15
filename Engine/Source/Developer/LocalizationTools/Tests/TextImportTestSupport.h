#pragma once

#include "TextCheckTestSupport.h"

#include <LocalizationTools/TextExportCommandlet.h>
#include <LocalizationTools/TextImportCommandlet.h>

#include <stdio.h>

// text-import 시험(PO·CSV)이 나눠 쓰는 도우미다(명령 부르기, 파일 고치기, 출력·파일 보기, 가져오기
// 저장소 꼴).
namespace rocks::textimporttest {

using texttooltest::CapturedOutput;
using texttooltest::CommandScratch;
using namespace rocks::textchecktest;

inline constexpr StringView KoreanAlpha = "Engine/Content/Localization/ko/Alpha.json5";
inline constexpr StringView KoreanUi = "Engine/Content/Localization/ko/Ui.json5";

// text-export 형식 인자다.
inline constexpr StringView ExportPoFormat = "--format=po";
inline constexpr StringView ExportCsvFormat = "--format=csv";
inline constexpr StringView ExportXliffFormat = "--format=xliff";

// 조립 버퍼 크기다.
inline constexpr usize ImportTextBytes = 4096;

// ko를 scratch의 name으로 format(ExportPoFormat·ExportCsvFormat·ExportXliffFormat) 내보내고
// 내보내기 id를 돌려준다.
inline String ExportKorean(const CommandScratch& scratch, const String& root, StringView name,
                           StringView format) {
    const String out = RootArgument(scratch, "--out=", name);
    const StringView args[] = {root.View(), "--culture=ko", out.View(), SyncDate, format};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextExportCommand(nullptr, Span<const StringView>(args), output);
    CHECK(ran);
    CHECK(ran && ran.Value() == TextExportCommandSuccess);
    const StringView marker = "(export ";
    const StringView text = captured.out.View();
    const usize at = text.Find(marker, StringComparison::CaseSensitive);
    String id(TextAllocator());
    CHECK(at != StringView::NotFound);
    if (at == StringView::NotFound) {
        Show(captured);
        return id;
    }

    const usize start = at + marker.ByteCount();
    const usize end = text.Find(")", StringComparison::CaseSensitive);
    CHECK(id.TryAssign(text.SliceBytes(start, end - start)));
    return id;
}

// text-import를 부르고 종료 코드를 돌려준다. files가 있으면 그 파일 시스템으로 읽고 쓴다.
inline int32 RunImport(Span<const StringView> args, CapturedOutput& captured,
                       platform::FileSystem* files = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextImportCommand(files, args, output);
    CHECK(ran);
    return ran ? ran.Value() : -1;
}

// 파일의 from 한 곳을 to로 바꾼다(정확히 한 곳이어야 한다).
inline void ReplaceOnce(const CommandScratch& scratch, StringView relative, StringView from,
                        StringView to) {
    const String bytes = scratch.Read(relative);
    const StringView text = bytes.View();
    const usize at = text.Find(from, StringComparison::CaseSensitive);
    CHECK(at != StringView::NotFound);
    if (at == StringView::NotFound) {
        printf("--- not found: %.*s\n%.*s", static_cast<int>(from.ByteCount()), from.Data(),
               static_cast<int>(text.ByteCount()), text.Data());
        return;
    }

    CHECK(text.Find(from, StringComparison::CaseSensitive, StringSearchDirection::FromStart,
                    at + 1) == StringView::NotFound);
    StringBuilder<ImportTextBytes> edited(TextAllocator());
    edited.Append(text.SliceBytes(0, at))
        .Append(to)
        .Append(text.SliceBytes(at + from.ByteCount(), text.ByteCount() - at - from.ByteCount()));
    CHECK(edited.Status());
    scratch.Write(relative, edited.View());
}

// 끝 줄을 본다(다르면 출력 전체를 보여 준다).
inline void ExpectEnd(const CapturedOutput& captured, StringView end) {
    CHECK(captured.out.View().EndsWith(end, StringComparison::CaseSensitive));
    if (!captured.out.View().EndsWith(end, StringComparison::CaseSensitive)) {
        Show(captured);
    }
}

// 줄마다 text에 있는지 본다(없는 줄은 보여 준다).
inline void ExpectLines(StringView text, Span<const StringView> lines) {
    for (const StringView line : lines) {
        CHECK(text.Contains(line, StringComparison::CaseSensitive));
        if (!text.Contains(line, StringComparison::CaseSensitive)) {
            printf("missing: %.*s\n--- in\n%.*s", static_cast<int>(line.ByteCount()), line.Data(),
                   static_cast<int>(text.ByteCount()), text.Data());
        }
    }
}

// text-sync가 entries(언어 항목 줄들)를 domain 파일에 쓴 모양이다(가져오기가 쓴 파일과 견준다).
// 원문에 없는 항목을 하나 더 두어 text-sync가 그 파일을 다시 쓰게 한다.
inline String SyncedKorean(StringView domain, StringView entries) {
    CommandScratch expected;
    const String root = RootArgument(expected);
    MakeCleanRepository(expected);
    Sync(root);
    StringBuilder<ImportTextBytes> all(TextAllocator());
    all.Append(entries);
    AppendAccepted(all, "Alpha.Old", "옛", "Old");
    WriteKorean(expected, domain, all.View());
    Sync(root);
    StringBuilder<256> path(TextAllocator());
    path.Append("Engine/Content/Localization/ko/").Append(domain).Append(".json5");
    return expected.Read(path.View());
}

inline void ExpectFile(const CommandScratch& scratch, StringView relative, StringView expected) {
    const String actual = scratch.Read(relative);
    CHECK(actual.View() == expected);
    if (actual.View() != expected) {
        printf("--- actual\n%.*s--- expected\n%.*s", static_cast<int>(actual.View().ByteCount()),
               actual.View().Data(), static_cast<int>(expected.ByteCount()), expected.Data());
    }
}

// 확정한 Alpha.Bye("잘 가" — state는 byeState), 번역 없는 Alpha.Hello, 확정 뒤 확인 요청인
// Common.Ok("확인")인 ko 저장소 꼴이다.
inline void MakeImportRepository(const CommandScratch& scratch, const String& root,
                                 StringView byeState = "translated") {
    MakeCleanRepository(scratch);
    Sync(root);
    StringBuilder<1024> alpha(TextAllocator());
    alpha.Append("    \"Alpha.Bye\": { text: \"잘 가\", translatedFrom: \"Bye\", state: \"")
        .Append(byeState)
        .Append("\", accepted: \"")
        .Append(TextAcceptanceHash("잘 가").View())
        .Append("\" },\n    \"Alpha.Hello\": { state: \"new\" },\n");
    WriteKorean(scratch, "Alpha", alpha.View());
    StringBuilder<1024> ui(TextAllocator());
    ui.Append(
          "    \"Common.Ok\": { text: \"확인\", translatedFrom: \"OK\", state: \"needs-review\", "
          "accepted: \"")
        .Append(TextAcceptanceHash("확인").View())
        .Append("\" },\n");
    WriteKorean(scratch, "Ui", ui.View());
}

} // namespace rocks::textimporttest
