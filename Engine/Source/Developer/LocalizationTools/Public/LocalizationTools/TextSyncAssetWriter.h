#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <LocalizationTools/TextSyncAssetSource.h>

// text-fix-ids `--apply`가 에셋의 문구 id를 바꿔 저장하려고 호스트에게 맡기는 쓰기
// interface다(Docs/Design/Localization 7.3절 "LZ5c3e2b2 구현 규칙"). 명령은 에셋을 쓸 줄 모르고
// (LocalizationTools는 AssetDatabase에 기대지 않는다), 에디터 패키지 집합과 DB 잠금을 가진 호스트가
// 에셋 하나를 열어 고른 문구 id만 바꿔 저장한다. 명령은 계획이 오류 없이 나온 뒤 에셋마다 한 번
// 부른다.
//
// 사용 예(호스트):
//   class HostWriter final : public TextSyncAssetWriter {
//       Result<void> ReissueTextIds(const TextSyncAssetEntry& entry, Span<const Guid> oldIds,
//                                   String& reason) noexcept override {
//           … // 잠금을 쥔 집합에서 entry.path 패키지를 찾아(AssetId가 entry.id와 다르면
//             // WrongContext) 고른 id만 재발급해 같은 경로에 저장
//       }
//   };
//   HostWriter writer;
//   TextSyncCommandContext context{&types, &assets, &writer};
//   auto fixed = RunTextFixIdsCommand(&context, args, output);
namespace rocks {

// 호스트가 구현한다. 명령 동안 명령을 부른 스레드에서만 부른다.
class TextSyncAssetWriter {
public:
    // entry 에셋에서 에셋 문구 id가 oldIds에 든 문구만 id를 DeriveDuplicatedTextId(entry.id, 옛
    // id)로 바꿔 저장한다(원문·다른 문구·AssetId는 그대로 — 미리보기 줄의 새 id와 같은 값). 같은
    // id의 모든 자리(본문·prefab override payload·중첩 구조)를 함께 바꾼다.
    // entry는 명령이 공급(TextSyncAssetSource::ListAssets)이 준 경로·id·파일로 짓는다. 호스트는
    // 에셋을 entry.path로 찾는다(같은 AssetId의 복사본이 있을 수 있어 id로 찾지 않는다). 그
    // 에셋의 AssetId가 entry.id와 다르면 WrongContext다. oldIds는 GuidLess 오름차순이고
    // 중복·null이 없으며 하나 이상이다. entry·oldIds·reason은 호출 동안만 유효하고, reason은 빈
    // 채로 온다.
    // 모으기 뒤 에셋이 바뀌어 oldIds 중 하나라도 그 에셋에 없으면 NotFound다. 호스트에 그 에셋이
    // 저장하지 않은 편집과 함께 열려 있으면, 디스크만 고치면 다음 저장이 덮어쓰므로 Busy로
    // 거부하거나 메모리 판에도 같이 적용한다(조용히 잃지 않는다).
    // 실패면 오류 코드를 돌려주고 사람이 읽을 이유(영어 — 비어도 된다)를 reason에 둔다. 명령은 그
    // 에셋의 진단을 내고 남은 에셋을 계속 쓴다(OutOfMemory는 명령 실패다). 실패한 에셋은 바뀌지
    // 않은 채여야 한다(반쯤 쓴 파일을 남기지 않는다).
    virtual Result<void> ReissueTextIds(const TextSyncAssetEntry& entry, Span<const Guid> oldIds,
                                        String& reason) noexcept = 0;

protected:
    ~TextSyncAssetWriter() = default;
};

} // namespace rocks
