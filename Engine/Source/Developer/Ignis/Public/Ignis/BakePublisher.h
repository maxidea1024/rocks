#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakePublishDesc.h>
#include <Ignis/BakePublishLevelResult.h>

namespace rocks {

struct BakedLightmapImages;

// 굽기 결과를 텍스처와 LevelLightingData 에셋으로 저장한다(Docs/Design/Ignis 14.16.1·14.16.2절 — UE
// FStaticLightingManager의 결과 적용과 `_BuiltData` 패키지). Level마다 새 이름의 텍스처를 모두
// 저장한 뒤 LevelLightingData 파일 하나를 바꾸는 순간이 확정이다. 그 앞에서 실패하면 새 텍스처를
// 지우므로 이전 결과가 그대로 남는다.
//
// Level 하나의 실패는 다른 Level을 막지 않는다. 그런 실패는 함수의 오류가 아니라 Levels()와
// Diagnostics()에 남는다(IGN040). 확정하지 않고 끝내면 소멸자가 새 텍스처를 지운다.
//
// 스레드: 게임 스레드에서만 쓴다. 저장이 있어 한 번에 atlas 하나나 Level 하나씩 나눠 부른다. 부르는
// 사이에 이 객체가 새로 열어 둔 패키지는 둘뿐이다: 처음 구운 Level과 그 의존, 그리고 자료가 전부터
// 열려 있었을 때의 새 텍스처.
//
// 예:
//   BakePublisher publisher;
//   Result<void> done = publisher.Begin(desc);
//   while (done && !builder.IsDone()) {
//       done = builder.BuildNext(images);   // 다른 스레드에서
//       for (usize index = 0; done && index < images.Size(); ++index) {
//           done = publisher.AddAtlas(Move(images[index]));
//       }
//   }
//   for (uint32 level = 0; done && level < publisher.Levels().Size(); ++level) {
//       done = publisher.PublishLevel(level);
//   }
class ROCKS_IGNIS_API BakePublisher {
public:
    BakePublisher() noexcept;
    ~BakePublisher();
    BakePublisher(const BakePublisher&) = delete;
    BakePublisher& operator=(const BakePublisher&) = delete;

    // 게시할 Level마다 자료 에셋과 텍스처 이름을 정하고, 도중에 멈춘 이전 게시가 남긴 텍스처를
    // 지운다. 한 번 부른다.
    //
    // 실패: InvalidArgument(빈 칸이 있거나, 저장하지 않은 Level이 있거나, 잠금이 이 프로젝트의 것이
    // 아님), OutOfMemory. 실패하면 다시 부르지 않는다.
    Result<void> Begin(const BakePublishDesc& desc) noexcept;

    // atlas 하나의 텍스처들을 저장한다. images의 배열은 가져간다. 그 Level이 이미 실패했으면
    // 아무것도 하지 않고 성공이다.
    //
    // 실패: InvalidArgument(Begin 전, 모르는 atlas, 두 번째 추가), OutOfMemory.
    Result<void> AddAtlas(BakedLightmapImages&& images) noexcept;

    // Level 하나를 확정한다. 그 Level의 atlas를 모두 더한 뒤에 부른다. level은 Levels()의 번호다.
    // 이미 실패했으면 아무것도 하지 않고 성공이다.
    //
    // 실패: InvalidArgument(Begin 전, 범위 밖, 두 번째 호출), NotReady(더하지 않은 atlas가 있음),
    // OutOfMemory.
    Result<void> PublishLevel(uint32 level) noexcept;

    // 확정하지 않은 Level의 새 텍스처를 지운다. 그 Level은 reason으로 끝난다.
    void Discard(ErrorCode reason = ErrorCode::Cancelled) noexcept;

    // BakeExtractResult::publishLevels와 같은 순서·길이다.
    Span<const BakePublishLevelResult> Levels() const noexcept;

    // Level마다의 IGN040이다. Error는 게시하지 못했다는 뜻이고(asset은 Level, detail은 ErrorCode),
    // Warning은 게시했지만 옛 텍스처를 지우지 못했다는 뜻이다(asset은 자료, detail은 ErrorCode,
    // values[0]은 남은 수). 남은 텍스처는 다음 게시가 지운다. 볼륨이 맞지 않는 Level마다의
    // IGN043과, 게시했지만 texel 상태 파일을 쓰지 못한 Level마다의 IGN044(Warning, asset은 Level,
    // detail은 ErrorCode)도 여기에 있다.
    Span<const BakeDiagnostic> Diagnostics() const noexcept;

private:
    struct State;

    UniquePtr<State> state_;
};

} // namespace rocks
