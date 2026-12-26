#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>

// text-sync·text-check가 에셋 문구를 모으려고 호스트에게 묻는 에셋
// 공급이다(Docs/Design/Localization 7.3절 "LZ5c3d1 구현 규칙"·"LZ5c3e1 구현 규칙"). 명령은 에셋을
// 열 줄 모르고(LocalizationTools는 AssetDatabase·World에 기대지 않는다), 에디터 패키지 집합과 편집
// World를 가진 호스트가 마운트의 에셋을 열거하고 에셋 하나를 열어 모은다. 명령은 열거를 경로 순으로
// 정렬하고 모은 문구를 Content 아래 첫 폴더의 domain에 넣어 `SyncTextFiles`(TextSyncAssets::Sync)에
// 넘긴다.
//
// 사용 예(호스트):
//   class HostAssets final : public TextSyncAssetSource {
//       Result<bool> HasMount(StringView mount) noexcept override { … }
//       Result<void> ListAssets(StringView mount, StringView contentFolder,
//                               Array<TextSyncAssetEntry>& out) noexcept override { … }
//       Result<void> GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
//                                AssetTextGatherResult& out, String& reason) noexcept override {
//           … // 패키지를 열고 GatherAssetTexts(input{…, asset, entry.file}, out)
//       }
//   };
//   HostAssets assets;
//   TextSyncCommandContext context{&types, &assets};
//   auto ran = RunTextSyncCommand(&context, args, output);
namespace rocks {

// 열거한 에셋(패키지) 하나다.
struct TextSyncAssetEntry {
    ROCKS_LOCALIZATIONTOOLS_API TextSyncAssetEntry() noexcept;

    // 논리 경로다(`/Engine/UI/Title` — 마운트 접두로 시작하고 빈 구성 요소가 없다).
    String path;
    // 에셋 id(AssetId)다. 명령이 `<path> <id 표준형>`으로 문구의 `asset`을 짓는다.
    Guid id;
    // 패키지 파일의 절대 경로다(진단 위치 — 명령이 저장소·프로젝트 기준으로 줄여 보인다).
    String file;
};

// 호스트가 구현한다. 마운트는 논리 경로 첫 구성 요소 글자다(`/Engine` — 저장소 엔진 루트의
// `<저장소>/Engine/Content`, `/Game` — `--project` 프로젝트 루트의 `<프로젝트>/Content`, `/Fishing`
// — 플러그인 Fishing의 `Content`, Docs/Design/AssetSystem 4.8절). 명령 동안 명령을 부른
// 스레드에서만 부른다(호스트는 에셋 객체의 소유 스레드에서 명령을 부른다).
class TextSyncAssetSource {
public:
    // mount를 호스트가 열었는지다. 명령은 플러그인 루트마다 먼저 묻고, 거짓이면(프로젝트가 켜지
    // 않은 플러그인 등) 그 루트의 에셋 문구를 그대로 둔다(TextSyncRoot::keepAssets).
    // `/Engine`·`/Game`은 묻지 않고 ListAssets를 부른다. 오류: 할당 실패 OutOfMemory.
    virtual Result<bool> HasMount(StringView mount) noexcept = 0;

    // mount의 모든 에셋 패키지를 out에 둔다(out의 앞 내용은 지운다 — 순서는 상관없다, 명령이 경로
    // 순으로 정렬한다). contentFolder는 명령이 그 마운트의 문구를 쓸 루트의 Content 폴더 절대
    // 경로다(`<저장소>/Engine/Content`·`<프로젝트>/Content`·`<플러그인>/Content` — 명령이 현재 작업
    // 폴더 기준으로 바꿔 준다). 빈 목록은 "이 마운트에 에셋이 없다"는 뜻이다(명령이 그 루트의
    // `Assets` 파일을 모두 지운다). 오류: 공급이 그 마운트를 열지 않았거나 연 마운트의 Content
    // 폴더가 contentFolder가 아님 WrongContext(빈 목록으로 답하지 않는다 — 다른 엔진·프로젝트의
    // 문구를 쓰거나 있는 번역을 지우지 않게), 열거 오류(색인·디렉터리), 할당 실패 OutOfMemory.
    // 명령은 실패를 `text-sync: failed (<오류 이름>)`으로 끝낸다.
    virtual Result<void> ListAssets(StringView mount, StringView contentFolder,
                                    Array<TextSyncAssetEntry>& out) noexcept = 0;

    // entry 에셋을 열어 문구를 out에 모은다(out의 앞 내용은 지운다 — 패키지 그래프는
    // GatherAssetTexts, 레벨·Prefab 본문은 호스트가 펼쳐 같은 꼴로). asset은 명령이 지은
    // `<논리 경로> <AssetId 표준형>`이고 문구의 `asset`에 그대로 쓴다(`file`은 entry.file — 다르면
    // 명령이 계약 위반 InvalidArgument로 끝난다).
    // 실패면 오류 코드를 돌려주고 사람이 읽을 이유(영어 — 비어도 된다)를 reason에 둔다. 명령은
    // 그 에셋의 진단을 내고 다른 에셋을 계속 본 뒤 파일을 쓰지 않는다(OutOfMemory는 명령 실패다).
    virtual Result<void> GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
                                     AssetTextGatherResult& out, String& reason) noexcept = 0;

protected:
    ~TextSyncAssetSource() = default;
};

} // namespace rocks
