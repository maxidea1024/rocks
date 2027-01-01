#pragma once

#include "AgentViewCamera.h"
#include "AgentViewPainter.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 에이전트가 기다리는 그림들이다(Docs/Design/EditorAgent/02-AssistantChat.ko.md 2.9절). 부른
// 순서대로 하나씩 그린다. 그리는 데 몇 프레임이 걸린다.
//
// 게임 스레드 전용이다.
class AgentViewQueue final {
public:
    // 이만큼 기다린 뒤에는 읽는 중인 콘텐츠가 빠진 그림도 준다.
    static constexpr uint64 MaxWaitMilliseconds = 5000;

    struct Ask {
        uint64 connection = 0;
        uint64 ticket = 0;
        // 도는 게임의 화면이다. 나머지 칸은 쓰지 않는다.
        bool isGame = false;
        ObjectHandle focus{};
        // focus의 상자는 그릴 때 읽는다.
        AgentViewWish wish{};
        // 그림의 긴 변(픽셀)이다.
        uint32 side = 0;
    };

    struct Answer {
        explicit Answer(Allocator& allocator) noexcept : text(allocator), png(allocator) {
        }

        uint64 connection = 0;
        uint64 ticket = 0;
        bool failed = false;
        StringBuilder<256> text;
        Array<uint8> png;
    };

    explicit AgentViewQueue(Allocator& allocator) noexcept
        : allocator_(allocator), asks_(allocator) {
    }

    bool Add(const Ask& ask) noexcept;
    // 부른 쪽이 거두었다. 답하지 않는다.
    void Cancel(uint64 ticket, AgentViewPainter* painter) noexcept;
    // 레벨이 닫힌다. 기다리던 것은 모두 실패로 답한다.
    void CloseLevel(AgentViewPainter* painter) noexcept;

    bool IsEmpty() const noexcept {
        return asks_.IsEmpty();
    }

    // 맨 앞의 것을 나아가게 한다. 끝났으면 answer를 채우고 참이다. now는 커지기만 하는 ms다.
    // world는 열린 레벨이고 없으면 null이다.
    bool Step(uint64 now, World* world, AgentViewPainter* painter, Answer& answer) noexcept;

private:
    enum class Stage : uint8 {
        Waiting,
        Drawing,
        Closed // 레벨이 닫혔다
    };

    struct Entry {
        Ask ask;
        Stage stage = Stage::Waiting;
        uint64 started = 0;
        AgentViewShot shot{};
    };

    // 맨 앞의 것이 끝났으면 참이다.
    bool Advance(Entry& entry, uint64 now, World* world, AgentViewPainter* painter,
                 Answer& answer) noexcept;
    bool Begin(Entry& entry, uint64 now, World& world, AgentViewPainter& painter,
               Answer& answer) noexcept;
    bool ReadGame(const Entry& entry, AgentViewPainter& painter, Answer& answer) noexcept;
    bool Finish(const Entry& entry, bool isComplete, AgentViewPainter& painter,
                Answer& answer) noexcept;
    static bool Fail(Answer& answer, StringView why) noexcept;

    Allocator& allocator_;
    Array<Entry> asks_;
};

} // namespace rocks::editor
