#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/CheatSet.h>

// 치트 집합 시험 fixture다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.7절 CVR8b): 추상 기반
// (치트 있음)과 구체 둘, 구체 A와 그 구체 파생 A2(A는 인스턴스가 없다), 서로 다른 함수의 콘솔 이름
// 겹침, 매개변수 형식 테이블 전부, Result<void> 실패, Authority, struct 검증 hook.
namespace rocks::world_fixture {

ROCKS_ENUM()
enum class CheatTeam : int32 {
    Red = 1,
    Blue = 2
};

ROCKS_STRUCT()
struct CheatDepth {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 level = 0;
    ROCKS_PROPERTY() float scale = 1.f;
};

// 음수 x를 거부하는 검증 hook을 가진 struct다.
ROCKS_STRUCT()
struct CheatSpot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() float x = 0.f;
    ROCKS_PROPERTY() float y = 0.f;
    ROCKS_PROPERTY() CheatDepth depth;

    static Result<void> Validate(const CheatSpot& spot) noexcept {
        return spot.x < 0.f ? Result<void>::Failure(ErrorCode::InvalidArgument)
                            : Result<void>::Success();
    }
};

// String 멤버를 가진 struct다(따옴표로 쓴 멤버 값 — 쉼표·괄호·공백을 담는다).
ROCKS_STRUCT()
struct CheatNote {
    ROCKS_GENERATED_BODY()

    explicit CheatNote(Allocator& allocator) noexcept : label(allocator) {
    }

    ROCKS_PROPERTY() String label;
    ROCKS_PROPERTY() int32 count = 0;
};

// 치트 Hook이 부르는 시험 함수다(치트 실행 중 할 일 — 사망 시험의 World 끝내기 등).
using CheatHook = void (*)(void* user) noexcept;

// 치트가 남긴 값이다(시험이 읽는다 — 모든 인스턴스가 같은 기록에 쓴다).
struct CheatRecord {
    int32 calls = 0;
    // 마지막으로 부른 치트 이름과 그 인스턴스 클래스 마커다.
    const char* last = "";
    char instance = '-';
    // 치트를 실행한 인스턴스의 World다(CheatSet::GetWorld).
    const World* world = nullptr;
    // 마지막 Grant의 CheatSet::Caller다.
    ObjectHandle caller;
    bool flag = false;
    int8 i8 = 0;
    int16 i16 = 0;
    int32 i32 = 0;
    int64 i64 = 0;
    uint8 u8 = 0;
    uint16 u16 = 0;
    uint32 u32 = 0;
    uint64 u64 = 0;
    float f32 = 0.f;
    double f64 = 0.0;
    // 문자열 인자는 앞 63 byte까지 담는다(NUL 끝).
    char text[64] = {};
    char word[64] = {};
    char localized[64] = {};
    Name named{};
    Guid guid{};
    AssetId asset{};
    CheatTeam team = CheatTeam::Red;
    TypeId classType{};
    CheatSpot spot;
    int32 sum = 0;
    // Label 치트의 CheatNote 값이다.
    char label[64] = {};
    int32 labelCount = 0;
};

// 기록을 돌려준다. ResetCheatRecord가 기본값으로 되돌린다(시험마다 처음에 부른다).
ROCKS_WORLDTESTFIXTURES_API CheatRecord& LastCheat() noexcept;
ROCKS_WORLDTESTFIXTURES_API void ResetCheatRecord() noexcept;

// Hook 치트가 부를 함수를 정한다(null이면 아무것도 하지 않는다). ResetCheatRecord가 비운다.
ROCKS_WORLDTESTFIXTURES_API void SetCheatHook(CheatHook hook, void* user) noexcept;

// 추상 기반이다(치트 Ping은 구체 둘이 물려받는다 — 겹침이 아니다).
ROCKS_CLASS(Abstract)
class ROCKS_WORLDTESTFIXTURES_API CheatBase : public CheatSet {
    ROCKS_GENERATED_BODY()

public:
    explicit CheatBase(Allocator& allocator) noexcept : CheatSet(allocator) {
    }

    // 인스턴스 마커다(파생이 정한다).
    virtual char Tag() const noexcept {
        return 'B';
    }

    ROCKS_FUNCTION(Cheat, Help = "Ping the cheat base")
    virtual void Ping() noexcept;
};

// 구체 A다(파생 A2가 있으므로 인스턴스가 없다).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API CheatAlpha : public CheatBase {
    ROCKS_GENERATED_BODY()

public:
    explicit CheatAlpha(Allocator& allocator) noexcept : CheatBase(allocator) {
    }

    char Tag() const noexcept override {
        return 'A';
    }

    // 매개변수 형식 테이블 전부(마지막 String은 줄의 나머지).
    ROCKS_FUNCTION(Cheat, Help = "Set every kind of value")
    void SetAll(bool flag, int8 i8, int16 i16, int32 i32, int64 i64, uint8 u8, uint16 u16,
                uint32 u32, uint64 u64, float f32, double f64, Name named, const Text& localized,
                Guid guid, CheatTeam team, const String& text) noexcept;

    ROCKS_FUNCTION(Cheat, Help = "Remember a set of extra values")
    void SetExtra(AssetId asset, ClassRef<CheatSet> type, StringView word) noexcept;

    ROCKS_FUNCTION(Cheat, Help = "Move to a spot")
    void Warp(const CheatSpot& spot, int32 times) noexcept;

    // 실패를 돌려주는 치트다(count가 음수면 InvalidArgument).
    ROCKS_FUNCTION(Cheat, Help = "Fail when the count is negative")
    Result<void> Check(int32 count) noexcept;

    // 서버 권한 치트다.
    ROCKS_FUNCTION(Cheat, Authority, Help = "Server only cheat")
    void Grant(int32 amount) noexcept;

    // Print 출력 시험이다.
    ROCKS_FUNCTION(Cheat, Help = "Print a line")
    void Say(const String& text) noexcept;
};

// A의 구체 파생 A2다(인스턴스가 만들어지고 A의 치트를 물려받는다).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API CheatAlphaTwo final : public CheatAlpha {
    ROCKS_GENERATED_BODY()

public:
    explicit CheatAlphaTwo(Allocator& allocator) noexcept : CheatAlpha(allocator) {
    }

    char Tag() const noexcept override {
        return '2';
    }

    void Ping() noexcept override;

    // 콘솔 이름 겹침(cheat.ai_debug)의 앞 것이다(TypeId 순서로 먼저 만난 인스턴스가 이긴다 — 시험이
    // 어느 쪽이 남았는지 기록으로 본다).
    ROCKS_FUNCTION(Cheat, Help = "AI debug from A2")
    void AIDebug() noexcept;
};

// 구체 B다.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API CheatBravo final : public CheatBase {
    ROCKS_GENERATED_BODY()

public:
    explicit CheatBravo(Allocator& allocator) noexcept : CheatBase(allocator) {
    }

    char Tag() const noexcept override {
        return 'C';
    }

    // CheatAlphaTwo::AIDebug와 콘솔 이름이 같다(AiDebug → cheat.ai_debug).
    ROCKS_FUNCTION(Cheat, Help = "AI debug from B")
    void AiDebug() noexcept;

    // 16개 매개변수(MaxFunctionParameters).
    ROCKS_FUNCTION(Cheat, Help = "Sum sixteen numbers")
    void Sum(int32 a0, int32 a1, int32 a2, int32 a3, int32 a4, int32 a5, int32 a6, int32 a7,
             int32 a8, int32 a9, int32 a10, int32 a11, int32 a12, int32 a13, int32 a14,
             int32 a15) noexcept;

    ROCKS_FUNCTION(Cheat, Help = "Remember a note")
    void Label(const CheatNote& note) noexcept;

    // SetCheatHook으로 정한 함수를 부른다.
    ROCKS_FUNCTION(Cheat, Help = "Run the test hook")
    void Hook() noexcept;

    // obj.set으로 장부 밖 객체(치트 집합 인스턴스)를 바꾸는 시험 필드다(24.7절 CVR8c).
    ROCKS_PROPERTY(Edit) int32 power = 0;
};

// 객체 콘솔 시험 대상이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.7절 CVR8c): 단일 값,
// ReadOnly, 검증 hook struct, 컨테이너, weak·소프트 참조.
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API ConsoleProbe : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ConsoleProbe(Allocator& allocator) noexcept : values(allocator), target(allocator) {
    }

    ROCKS_PROPERTY(Edit) int32 health = 0;
    ROCKS_PROPERTY(ReadOnly, Edit) int32 fixed = 7;
    ROCKS_PROPERTY(Edit) CheatSpot spot;
    ROCKS_PROPERTY(Edit) Array<int32> values;
    ROCKS_PROPERTY(Edit) WeakObjectRef<ConsoleProbe> buddy;
    ROCKS_PROPERTY(Edit) SoftObjectRef<ConsoleProbe> target;
};

// 파생 클래스다(obj.list가 파생을 함께 쓰는지 본다).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API ConsoleProbeChild final : public ConsoleProbe {
    ROCKS_GENERATED_BODY()

public:
    explicit ConsoleProbeChild(Allocator& allocator) noexcept : ConsoleProbe(allocator) {
    }

    ROCKS_PROPERTY(Edit) int32 extra = 0;
};

} // namespace rocks::world_fixture
