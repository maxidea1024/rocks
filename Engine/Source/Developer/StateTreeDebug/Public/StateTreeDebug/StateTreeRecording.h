#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <StateTreeDebug/StateTreeRecordedAsset.h>
#include <StateTreeDebug/StateTreeTimeline.h>

namespace rocks {

class TraceStreamDecoder;
struct DecodedRecord;

// trace에서 읽은 StateTree 실행 기록이다(Docs/Design/StateTree 14.6절). 이름까지 담겨 있어 에셋이
// 필요 없다. 읽은 뒤에는 decoder가 없어도 된다.
//
// 사용 예:
//   TraceStreamDecoder decoder(allocator);
//   StateTreeRecording recording(allocator);
//   if (!decoder.Decode(bytes) || !recording.Read(decoder)) { ... }
//   for (const StateTreeTimeline& run : recording.Instances()) { ... }
class ROCKS_STATETREEDEBUG_API StateTreeRecording {
public:
    explicit StateTreeRecording(Allocator& allocator) noexcept;
    ~StateTreeRecording() noexcept;
    StateTreeRecording(const StateTreeRecording&) = delete;
    StateTreeRecording& operator=(const StateTreeRecording&) = delete;

    // decoder의 기록으로 다시 채운다. StateTree 기록이 없는 trace면 빈 채로 성공한다. 손실과 잘림은
    // 실패가 아니다(LostRecords·IsTruncated). 오류: 할당 실패(그러면 비어 있다).
    Result<void> Read(const TraceStreamDecoder& decoder) noexcept;

    void Clear() noexcept;

    Span<const StateTreeRecordedAsset> Assets() const noexcept {
        return assets_.View();
    }

    // 첫 사건 순이다.
    Span<const StateTreeTimeline> Instances() const noexcept {
        return instances_.View();
    }

    // 없으면 nullptr이다. 기록이 바뀔 때까지 유효하다(Read·Clear, StateTreeRecorder의 기록이면 다음
    // 사건).
    const StateTreeRecordedAsset* FindAsset(uint32 number) const noexcept;
    const StateTreeTimeline* FindInstance(uint64 instance) const noexcept;

    // 이름을 찾는다. 정의가 없으면 빈 글이다.
    StringView StateName(uint32 asset, StateTreeStateHandle state) const noexcept;
    StringView NodeName(uint32 asset, StateTreeIndex16 node) const noexcept;

    // 가장 늦은 사건의 World 시각이다(초). 사건이 없으면 0이다.
    double LastWorldTime() const noexcept {
        return lastWorldTime_;
    }

    // StateTree 채널이 버린 기록 수다. 붙일 데를 잃은 기록과 내용이 깨진 기록, World 시각이 앞
    // 사건보다 이르거나 유한하지 않은 사건도 센다. StateTreeRecorder의 기록이면 할당에 실패했거나
    // World 시각이 그런 사건의 수다.
    uint64 LostRecords() const noexcept {
        return lostRecords_;
    }

    // 정의를 잃은 에셋·상태·노드·전환과, 주인과 에셋을 모르는 실행의 수다. 0이 아니면 이름이 빈
    // 것이 있다.
    uint64 MissingDefinitions() const noexcept {
        return missingDefinitions_;
    }

    // 스트림이 기록 중간에서 끝났는지다. 그 앞까지는 읽었다.
    bool IsTruncated() const noexcept {
        return truncated_;
    }

private:
    friend class StateTreeRecorder;

    struct Types;

    Result<void> ReadAll(const TraceStreamDecoder& decoder) noexcept;
    Result<void> ReadDefinition(const Types& types, const DecodedRecord& record) noexcept;
    Result<void> ReadEvent(const DecodedRecord& record) noexcept;
    Result<void> ReadRun(const DecodedRecord& record, StateTreeTimeline& timeline) noexcept;
    Result<void> ReadDetail(const Types& types, const DecodedRecord& record) noexcept;
    // 이 World 시각의 사건을 붙일 수 있는지다. 앞 사건보다 이르거나 유한하지 않으면 세고 거짓이다.
    bool TakesTime(uint64 instance, double worldTime) noexcept;
    Result<void> AddEvent(StateTreeTimeline& timeline,
                          const StateTreeRecordedEvent& event) noexcept;
    void CountLoss(const Types& types, const DecodedRecord& record) noexcept;
    void CountMissing() noexcept;
    // 깨진 글이면 세고 빈 글을 준다.
    StringView ReadText(Span<const uint8> bytes) noexcept;
    Result<StateTreeRecordedAsset*> AssetOf(uint32 number) noexcept;
    Result<StateTreeTimeline*> TimelineOf(uint64 instance) noexcept;

    Allocator* allocator_;
    Array<StateTreeRecordedAsset> assets_;
    Array<StateTreeTimeline> instances_;
    HashMap<uint32, uint32> assetIndex_;
    HashMap<uint64, uint32> instanceIndex_;
    double lastWorldTime_ = 0.0;
    uint64 lostRecords_ = 0;
    uint64 missingDefinitions_ = 0;
    bool truncated_ = false;
};

} // namespace rocks
