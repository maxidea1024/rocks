#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRefs.h>
#include <Object/TypeRegistry.h>
#include <World/CheatSet.h>
#include <World/World.h>

namespace rocks {

namespace config {

class ConfigContext;

} // namespace config

// obj.list가 쓰는 객체 줄 수 상한이다(넘으면 `... <n> more`로 끝낸다 —
// Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.5절).
inline constexpr usize ObjectConsoleMaxLines = 1000;

// 치트 함수 도구 이름의 콘솔 이름을 out에 쓴다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md
// 24.2절 — 메타 컴파일러 CheatRules.ConsoleName과 같은 규칙, 양쪽 시험이 같은 테이블을 쓴다).
// `cheat.` + 도구 이름의 소문자 밑줄 형태다: 대문자 앞에 `_`를 넣되, 앞 글자가 소문자·숫자이거나 앞
// 글자가 대문자이고 뒤 글자가 소문자일 때만 넣는다. 이미 있는 `_`는 그대로 둔다. out을 먼저 비운다.
// 문법 검사는 하지 않는다(config::IsConsoleSettingName으로 본다). 오류: 할당 실패.
//
// 사용 예:
//   String name(allocator);
//   REQUIRE(CheatConsoleName("GiveItem", name));   // "cheat.give_item"
//   // "SpawnAI" -> "cheat.spawn_ai", "AIDebug" -> "cheat.ai_debug"
//   // "Teleport2D" -> "cheat.teleport2_d"
ROCKS_WORLD_API Result<void> CheatConsoleName(StringView toolName, String& out) noexcept;

// 클라이언트에서 부른 Authority 치트를 서버로 넘기는 곳이다(Docs/Design/GameNetworking 8.18절).
// 네트워크가 구현해 CheatSystem::SetForwarder로 건다.
class CheatForwarder {
public:
    // line은 이름과 인자다. 인자는 서버가 읽는다. 넘겼는지, 못 넘겼으면 왜인지를 out에 줄로 쓴다.
    // 오류: out의 것.
    virtual Result<void> ForwardCheat(StringView line, StringBuilderBase& out) noexcept = 0;

protected:
    ~CheatForwarder() = default;
};

// 게임 World의 치트 집합과 치트 콘솔 명령이다(UE UCheatManager 생성·확장 수집 대응 —
// Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.4절). World 모듈 Startup이 World Subsystem
// catalog에 올리고, Game·Tryout World(WorldSubsystemGameOnly)이고 출시 빌드가 아닐 때 만든다.
//
// - Initialize: World 설정 문맥(WorldDesc::settings)이 없거나 출시 규칙이면 아무것도 하지 않는다.
//   아니면 그때 등록된 CheatSet 파생 클래스 중 추상이 아니고 다른 구체 CheatSet 클래스의 기반이
//   아닌 클래스마다 인스턴스를 하나 만든다(World 장부 밖 객체 — RootRef로 쥔다). 인스턴스 클래스
//   사슬의 Cheat 함수마다 콘솔 명령(CheatConsoleName)을 이 Subsystem을 처리기로 더한다(같은
//   FunctionId는 한 번 — TypeId 순서로 처음 만난 인스턴스). 다른 함수와 콘솔 이름이 겹치거나 다른
//   등록과 겹치면 그 함수를 Warning 로그로 건너뛴다. 할당 실패는 Initialize 실패다(더한 것은
//   되돌린다). World를 만든 뒤 로드된 모듈의 CheatSet은 다음 World부터 들어온다.
// - 대상 World: 게임 World가 여럿이면 처리기를 마지막에 더한 World가 실행하고, 그 World가 끝나면
//   앞 World로 돌아간다(설정 문맥의 처리기 쌓기 — 24.3절).
// - 실행(설정 Sync 5단계, 게임 lane): 순서는 다음과 같다.
//   1. 치트 허용(ConfigContext::CheatsAllowed(World 범위))
//   2. Authority 함수면 네트워크 역할이 Client가 아님(Client면 SetForwarder의 것에 넘긴다)
//   3. 인자 읽기
//   4. FunctionCall 호출
//   거부는 그 입력의 콘솔 출력에 `<이름> <사유>` 줄로 쓴다. 인자 값 오류는
//   `<이름> <매개변수>[.<경로>]: <사유>` 줄과 `usage: <이름> <usage>` 줄이고, 호출 실패는
//   `<이름>: cheat failed (<오류>)` 줄이다.
//   인자는 매개변수마다 토큰 하나다.
//   - 공백으로 나눈다. `"…"`는 따옴표 문자열이다(`\"`·`\\` escape).
//   - `(…)`는 struct 대입 묶음이다(`(pos.x=1,count=2)`). 안쪽 struct는 경로나 중첩 괄호로
//     쓴다(`pos=(x=1,y=2)`). `()`는 기본값이다.
//   - struct 멤버 값의 따옴표는 풀어서 넘긴다. 쉼표·괄호를 담은 String 멤버는 따옴표로 쓴다
//     (`(label="a, (b)")`).
//   - 마지막 매개변수가 String·StringView면 줄의 나머지를 그대로 받는다.
//   - 단일 값은 ReflectionText 표기이고 enum은 이름이나 수다.
//   치트는 자기 World를 동기적으로 끝내면 안 된다(실행 중 Deinitialize는 Fatal — 끝내기는 다음
//   프레임 요청으로 한다, UE travel과 같다).
// - 객체 콘솔(24.5절): 치트 명령과 함께 obj.list·obj.get·obj.set을 같은 처리기 쌓기로 더한다
//   (obj.set만 치트 — 실행 때 치트 허용을 다시 본다). 객체 지정은 `#<slot>:<generation>`,
//   `<outermost 이름>`, `<outermost 이름>:<경로>`이고 obj.list 출력과 왕복한다. 값은
//   ReflectionText 줄(`<경로>=<값>`)이다.
// - Deinitialize: 더한 처리기를 모두 빼고 인스턴스 RootRef를 놓는다.
//
// 사용 예(호스트):
//   static const WorldSubsystemType types[] = {CheatSystem::Type()};
//   desc.subsystems = types;
//   desc.settings = &config;   // 없으면 치트가 없다
//
// 스레드: World의 게임 스레드(설정 문맥의 소유 스레드와 같아야 한다) 전용이다.
class ROCKS_WORLD_API CheatSystem final : public WorldSubsystem {
public:
    explicit CheatSystem(Allocator& allocator) noexcept;
    ~CheatSystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Cheat", 의존 없음, Game·Tryout World이고 출시
    // 빌드가 아닐 때만 만든다).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // 네트워크 역할이 Client인 동안 Authority 치트를 넘길 곳이다. null이면 거부한다. forwarder는 이
    // World보다 오래 살거나 먼저 뗀다.
    void SetForwarder(CheatForwarder* forwarder) noexcept {
        forwarder_ = forwarder;
    }

    // 만든 치트 집합 인스턴스 수다(TypeId 순서).
    usize CheatSetCount() const noexcept {
        return instances_.Size();
    }

    // index번째 치트 집합 인스턴스 handle이다(World registry — 범위 밖이면 null).
    ObjectHandle CheatSetAt(usize index) const noexcept;

    // 더한 치트 명령 수와 index번째 명령의 콘솔 이름·usage다(범위 밖이면 빈 view).
    usize CommandCount() const noexcept {
        return commands_.Size();
    }

    StringView CommandName(usize index) const noexcept;
    StringView CommandUsage(usize index) const noexcept;

private:
    struct Instance {
        RootRef<CheatSet> root;
        TypeId type{};
    };

    struct Command {
        explicit Command(Allocator& allocator) noexcept : name(allocator), usage(allocator) {
        }

        String name;
        String usage;
        // 함수 ID와 그 함수를 단 인스턴스(instances_ 위치)다.
        Guid function{};
        usize instance = 0;
        bool authority = false;
        // 설정 문맥에 처리기를 더했는지다.
        bool added = false;
    };

    // 설정 문맥이 부르는 동적 명령 실행 함수다(대상은 이 Subsystem).
    static Result<void> Run(cvar::CommandContext& context, StringView arguments) noexcept;
    // 객체 콘솔 명령 셋의 실행 함수다(CheatSystemObjects.cpp — 명령 이름으로 고른다).
    static Result<void> RunObject(cvar::CommandContext& context, StringView arguments) noexcept;

    Result<void> CreateInstances(TypeRegistry& types) noexcept;
    Result<void> CollectCommands(TypeRegistry& types) noexcept;
    Result<void> AddCommand(TypeRegistry& types, const FunctionSchema& function, usize instance,
                            String& name) noexcept;
    Result<void> Execute(cvar::CommandContext& context, const Command& command,
                         StringView arguments) noexcept;
    // 객체 콘솔 명령 셋을 더한다(다른 등록과 겹치면 Warning으로 건너뛴다). 오류: 할당 실패.
    Result<void> AddObjectCommands() noexcept;
    // 더한 객체 콘솔 처리기를 뺀다.
    void RemoveObjectCommands() noexcept;
    Result<void> ListObjects(cvar::CommandContext& context, StringView arguments) noexcept;
    Result<void> ShowObject(cvar::CommandContext& context, StringView arguments) noexcept;
    Result<void> SetObjectValue(cvar::CommandContext& context, StringView arguments) noexcept;
    // object의 path 줄들(obj.get 규칙)을 쓴다. 반환은 쓴 줄이 있었는지다(내보내기 실패 줄을 썼으면
    // 참).
    Result<bool> WriteObjectValues(cvar::CommandContext& context, StringView command,
                                   ObjectHandle object, StringView path) noexcept;
    // 더한 처리기를 빼고 인스턴스·명령을 비운다. 치트 실행 중이면 Fatal이다.
    void Release() noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    config::ConfigContext* config_ = nullptr;
    CheatForwarder* forwarder_ = nullptr;
    Array<Instance> instances_;
    Array<Command> commands_;
    // 더한 객체 콘솔 명령의 비트다(obj.list·obj.get·obj.set 순서).
    uint32 objectCommands_ = 0;
    // Run·RunObject가 명령을 실행하는 동안 참이다(그동안 Release는 Fatal).
    bool executing_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::CheatSystem, ROCKS_WORLD_API)
