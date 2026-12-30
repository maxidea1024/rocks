#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <SparksDebugLink/DebugLinkConnection.h>
#include <TestSupport/Test.h>

// 게임에 붙는 디버거 adapter 노릇을 하는 시험 스레드다(Docs/Design/SparksDebugger.ko.md 5.2절).
namespace rocks::test::script_debug {

using sparks::DebugLinkConnection;
using sparks::DebugLinkPeer;

inline constexpr uint32 PatienceMs = 20'000;

// adapter다. 확인은 이 스레드에서 모으고 주 스레드가 단언한다.
struct Adapter {
    using Script = void (*)(Adapter& adapter) noexcept;

    explicit Adapter(Script steps) noexcept
        : text(allocator), failedOn(allocator), document(allocator), peer(allocator),
          script(steps) {
    }

    bool Start() noexcept {
        return thread.Start(
                   [](void* context) noexcept {
                       Adapter& self = *static_cast<Adapter*>(context);
                       if (self.Attach()) {
                           self.script(self);
                       } else {
                           self.Expect(false, __LINE__);
                       }

                       self.link.Close();
                       self.lost.Store<platform::MemoryOrder::Release>(self.failedLine != 0);
                   },
                   this) == platform::ThreadStatus::Success;
    }

    // 게임이 채널을 열기를 기다려 붙는다. 게임보다 먼저 시작해도 된다.
    bool Attach() noexcept {
        const uint64 deadline = platform::MonotonicNanoseconds() + uint64(PatienceMs) * 1'000'000;
        for (;;) {
            const auto attached = link.Connect(platform::CurrentProcessId(), PatienceMs, peer);
            if (attached || attached.Error() != ErrorCode::NotFound ||
                platform::MonotonicNanoseconds() >= deadline) {
                return static_cast<bool>(attached);
            }

            platform::SleepFor(1);
        }
    }

    // 붙지 못했거나 어긋난 채로 떠났다. 게임이 그 디버거를 끝없이 기다리지 않게 하는 데 쓴다.
    bool IsLost() const noexcept {
        return lost.Load<platform::MemoryOrder::Acquire>();
    }

    // 스크립트가 끝나기를 기다리고 결과를 단언한다. 끝나지 않으면 연결을 끊어 끝낸다.
    void Finish() noexcept {
        if (thread.WaitForCompletion(PatienceMs) != platform::WaitResult::Signaled) {
            CHECK(false);
            link.Shutdown();
        }

        CHECK(thread.Join() == platform::ThreadStatus::Success);
        CHECK(failedLine == 0);
        if (failedLine != 0) {
            StringBuilder<256> note(allocator);
            note.AppendFormat("adapter failed at line {} on {}\n", failedLine, failedOn.View());
            platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        }
    }

    void Expect(bool condition, int line) noexcept {
        if (failedLine == 0 && !condition) {
            failedLine = line;
            static_cast<void>(failedOn.TryAssign(text.View()));
        }
    }

    // 다음 메시지를 읽는다. 실패하면 빈 객체다.
    JsonValue Next() noexcept {
        const auto read = link.Read(text);
        const bool parsed = read && read.Value() && document.Parse(text.View()).Succeeded();
        if (!parsed) {
            Expect(false, __LINE__);
            static_cast<void>(document.Parse("{}"));
        }

        return document.Root();
    }

    // 요청을 보내고 그 답을 읽는다. 사이에 온 이벤트가 있으면 실패다.
    JsonValue Ask(StringView request) noexcept {
        StringBuilder<256> message(allocator);
        message.AppendFormat("{{\"id\":{},{}}}", ++sent, request);
        Expect(static_cast<bool>(link.Write(message.View())), __LINE__);
        const JsonValue answer = Next();
        const JsonValue id = answer.Find("id");
        Expect(id.IsValid() && id.TryGetUInt64().Value() == sent, __LINE__);
        return answer;
    }

    // Ask의 답이 ok다.
    JsonValue Must(StringView request, int line) noexcept {
        const JsonValue answer = Ask(request);
        Expect(IsOk(answer), line);
        return answer;
    }

    static bool IsOk(const JsonValue& answer) noexcept {
        const JsonValue ok = answer.Find("ok");
        return ok.IsValid() && ok.IsBool() && ok.GetBool();
    }

    static StringView Field(const JsonValue& value, StringView name) noexcept {
        const JsonValue field = value.Find(name);
        return field.IsValid() && field.IsString() ? field.GetString() : StringView("<none>");
    }

    static uint64 Whole(const JsonValue& value, StringView name) noexcept {
        const JsonValue field = value.Find(name);
        const auto number =
            field.IsValid() ? field.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::NotFound);
        return number ? number.Value() : ~uint64(0);
    }

    // 다음 메시지가 event다.
    JsonValue Event(StringView event, int line) noexcept {
        const JsonValue message = Next();
        Expect(Field(message, "event") == event, line);
        return message;
    }

    void Stopped(StringView why, uint64 line, int at) noexcept {
        const JsonValue message = Event("stopped", at);
        Expect(Field(message, "reason") == why && Whole(message, "line") == line, at);
    }

    // variables에서 이름이 name인 것이다.
    static JsonValue Variable(const JsonValue& answer, StringView name) noexcept {
        const JsonValue list = answer.Find("variables");
        for (usize index = 0; index < list.Size(); ++index) {
            if (Field(list.At(index), "name") == name) {
                return list.At(index);
            }
        }

        return JsonValue();
    }

    SystemAllocator allocator;
    DebugLinkConnection link;
    String text;
    String failedOn; // 처음 어긋난 메시지
    JsonDocument document;
    DebugLinkPeer peer;
    Script script;
    platform::Thread thread;
    platform::Atomic<bool> lost{false};
    uint64 sent = 0;
    int failedLine = 0;
};

} // namespace rocks::test::script_debug
