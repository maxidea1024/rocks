#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/CompositeFont.h>
#include <UiFramework/Assets/UiFontSource.h>
#include <UiFramework/Text/FontUse.h>
#include <UiWindowHost/Text/UiFontSourceId.h>

namespace rocks::ui {

// FontText에 붙은 글꼴 소스와, 소스마다 키 하나에 하나인 글꼴 기록이다(Docs/Design/UiToolkit
// 53.21.5절 10–17항). 기록의 상태는 처음 쓸 때와 Update에서만 바뀐다. 셰이핑 도중에 소스가
// 준비되어도 다음 Update까지 앞 상태로 답하므로, 기다리던 글자를 다시 셰이핑할 계기(세대)가
// 사라지지 않는다.
//
// 스레드: 게임 lane. faces는 이 객체보다 오래 살아야 한다.
class FontSourceTable final {
public:
    // 글자가 쓸 글꼴 에셋이다.
    struct Font {
        // null이면 호스트 기본 글꼴을 쓴다.
        text::ResolvedCompositeFont* composite = nullptr;
        // 읽는 중이다(composite는 null).
        bool pending = false;
        SharedPtr<FontUse> use;
    };

    // 소스 없는 글자의 칸을 넣고 만든다. 오류: OutOfMemory.
    static Result<UniquePtr<FontSourceTable>> TryCreate(Allocator& allocator,
                                                        text::FontFaceCache& faces) noexcept;

    FontSourceTable(Allocator& allocator, text::FontFaceCache& faces) noexcept;
    // 붙은 소스를 모두 뗀다.
    ~FontSourceTable() noexcept;

    FontSourceTable(const FontSourceTable&) = delete;
    FontSourceTable& operator=(const FontSourceTable&) = delete;

    Result<UiFontSourceId> Add(UiFontSource& source) noexcept;
    // 소스를 떼고 기록을 놓는다. 놓은 조합 글꼴이 있으면 참이다(글리프를 비울 때다).
    bool Remove(UiFontSourceId id) noexcept;

    // key의 글꼴이다. 처음 쓰는 키면 소스에 알리고 상태를 정한다. culture는 지금 글꼴 언어다. 오류:
    // 뗀 소스 Destroyed, 없는 번호 InvalidArgument, 소스의 Acquire 오류, OutOfMemory.
    Result<Font> Use(UiFontSourceId id, UiAssetKey key, StringView culture) noexcept;

    // Update가 바꾼 것이다.
    struct Changes {
        // 어느 소스의 세대가 올랐다.
        bool generation = false;
        // 쓰던 조합 글꼴을 놓았다. 옛 face와 글리프를 비운다.
        bool flush = false;
    };

    // 바뀐 소스의 기록을 새 상태로 맞춘다. 프레임마다 한 번 부른다.
    Changes Update(StringView culture) noexcept;

    // 다음 Update가 그 소스의 세대를 올리게 한다.
    void RequestReshape(UiFontSourceId id) noexcept;

    // 다음 Update가 다시 할 일이 남았는지다(RequestReshape를 받았거나 반영하지 못한 기록이 있다).
    bool HasPendingRetry() const noexcept;

    uint64 Generation(UiFontSourceId id) const noexcept;

    // 사용권을 쥔 레이블이 없는 기록을 놓는다. 놓은 조합 글꼴이 있으면 참이다.
    bool ReleaseUnused() noexcept;

    usize FontCount() const noexcept;

    // 모든 조합 글꼴의 culture 표를 out에 차례로 만든다(아무것도 바꾸지 않는다). ApplyCulture가
    // 같은 차례로 쓴다. 그 사이 다른 함수를 부르지 않는다. 오류: OutOfMemory.
    Result<void> BuildCulture(StringView culture,
                              Array<text::CompositeFontCulture>& out) const noexcept;
    void ApplyCulture(Array<text::CompositeFontCulture>& prepared) noexcept;

private:
    enum class State : uint8 {
        Pending,
        // 조합 글꼴이 있다.
        Composite,
        // 호스트 기본 글꼴을 쓴다.
        Host,
    };

    struct Record {
        UiAssetKey key;
        WeakPtr<FontUse> use;
        UniquePtr<text::ResolvedCompositeFont> composite;
        State state = State::Pending;
        uint64 version = 0;
        // version의 상태를 아직 반영하지 못했다(처음이거나 메모리가 모자랐다).
        bool stale = true;
        // 쓸 수 없다고 이미 알렸다.
        bool warned = false;
    };

    struct Slot {
        explicit Slot(Allocator& allocator) noexcept : records(allocator) {
        }

        // None 칸과 뗀 소스는 null이다.
        UiFontSource* source = nullptr;
        bool removed = false;
        // 다음 Update가 세대를 올린다.
        bool reshape = false;
        // 반영하지 못한 기록이 있다.
        bool stale = false;
        uint64 revision = 0;
        uint64 generation = 0;
        Array<Record> records;
    };

    // 번호의 칸이다(없으면 null).
    Slot* Find(UiFontSourceId id) noexcept;
    const Slot* Find(UiFontSourceId id) const noexcept;
    // 소스의 지금 상태를 기록에 반영한다. 바뀐 것을 changes에 더한다.
    void Refresh(Slot& slot, Record& record, StringView culture, Changes& changes) noexcept;
    // 호스트 기본 글꼴로 대신하는 것을 키마다 한 번 알린다.
    static void WarnHostFont(Record& record, const char* reason) noexcept;
    // 소스에서 떼며 기록을 모두 놓는다.
    bool Detach(Slot& slot) noexcept;

    Allocator& allocator_;
    text::FontFaceCache& faces_;
    // 번호가 곧 자리다. 뗀 칸도 남겨 번호를 다시 쓰지 않는다.
    Array<Slot> slots_;
};

} // namespace rocks::ui
