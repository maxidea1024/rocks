#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <TextCatalog/TextService.h>

// 호스트가 TextService보다 먼저 쿠킹한 게임의 문구 파일 목록을 얻는 도구다(Docs/Design/Localization
// 7.6절 "LZ5b2c3 구현 규칙").
namespace rocks {

// 쿠킹 루트의 매니페스트가 묶은 문구 파일 목록이다. TextService는 시작 화면과 엔진보다 먼저 서므로
// 호스트가 이것으로 매니페스트를 먼저 연다. 여는 정책(서명 봉투·출시 빌드)은
// EngineAssetsSubsystem과 같다. 엔진은 나중에 매니페스트를 스스로 다시 연다.
//
// EngineAssetsSubsystem::SetContentTrust를 쓰는 게임은 Open보다 먼저 부른다. 게임 스레드에서 쓴다.
//
// 사용 예(엔진 호스트의 부트):
//   HostCookedTexts cooked;
//   (void)cooked.Open(cookedRoot);          // 실패는 Open이 로그로 남겼다 — 문구 없이 시작한다
//   HostTextServiceDesc desc;
//   desc.cookedTexts = cooked.Files();      // StartHostTextService가 복사한다
//   auto text = StartHostTextService(desc);
class ROCKS_ENGINEASSETS_API HostCookedTexts {
public:
    HostCookedTexts() noexcept;
    ~HostCookedTexts() noexcept;
    HostCookedTexts(const HostCookedTexts&) = delete;
    HostCookedTexts& operator=(const HostCookedTexts&) = delete;

    // cookedRoot(ResolveCookedRoot의 결과)의 매니페스트를 열어 목록을 채운다(먼저 비운다).
    // 파일 내용은 읽지 않는다 — TextService가 읽을 때 크기와 해시를 대조한다.
    //
    // 오류(목록은 비어 있다): OpenCookedManifest의 오류, 할당 실패. 출시 빌드는 Error, 개발 빌드는
    // Warning을 남긴다. 다만 개발 빌드에서 쿠킹한 것이 없으면(NotFound) 남기지 않는다 — 번역 파일을
    // 읽는 보통 실행이다. 서명하지 않은 쿠킹의 경고는 엔진이 매니페스트를 열 때 남긴다.
    Result<void> Open(StringView cookedRoot) noexcept;

    // 문구 파일 목록이다(매니페스트의 언어 순). 다음 Open이나 파괴까지 유효하다.
    Span<const CookedTextFile> Files() const noexcept;

private:
    // files_의 뷰가 가리키는 글자다(파일마다 언어, 경로 차례).
    Array<String> strings_;
    Array<CookedTextFile> files_;
};

} // namespace rocks
