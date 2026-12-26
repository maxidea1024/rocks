#pragma once

#include <Abilities/AbilityFailure.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AbilitySystemComponent;
class World;

namespace detail {

class AbilitySystemState;
class ConsoleChoices;

// 콘솔 명령 game.abilities.*가 하는 일이다(Docs/Design/Abilities 11.1.2절). 명령의 등록과 인자는
// AbilityCommands가, 언제 어느 World인지는 AbilityConsoleSubsystem이 맡는다.
//
// 명령의 결과도 하지 못한 까닭도 out 뒤에 영어 글로 적는다. 글을 적지 못한 것은 out의 Status가
// 안다. actor와 ability 같은 이름은 11.1.2절의 표대로 읽는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityConsole {
public:
    explicit AbilityConsole(Allocator& allocator) noexcept;
    ~AbilityConsole();

    AbilityConsole(const AbilityConsole&) = delete;
    AbilityConsole& operator=(const AbilityConsole&) = delete;

    // 이제부터 world를 다룬다. world는 Close까지 산다.
    void Open(World& world) noexcept;

    // world를 놓는다. 읽기를 기다리던 효과는 걸지 않고 알린다. 다루던 World가 아니면 아무 일도 하지
    // 않는다.
    void Close(const World& world) noexcept;

    // 다 읽은 효과를 걸고 결과를 로그에 남긴다. 기다리는 효과가 있으면 AbilityWorldSubsystem이
    // World의 Tick에서 부른다. 효과를 들은 게임이 맵을 바꿔도 World가 그 안에서 사라지지 않는다.
    void Update() noexcept;

    void List(StringBuilderBase& out) noexcept;
    void Dump(StringView actor, StringBuilderBase& out) noexcept;
    void Why(StringView ability, StringView actor, StringBuilderBase& out) noexcept;

    // arguments는 `[level] [actor]`다.
    void Give(StringView asset, StringView arguments, StringBuilderBase& out) noexcept;
    void Activate(StringView ability, StringView actor, StringBuilderBase& out) noexcept;
    void Cancel(StringView ability, StringView actor, StringBuilderBase& out) noexcept;
    // arguments는 `[level] [actor]`다. 효과를 읽어야 하면 걸기는 다음 Tick으로 미룬다.
    void Apply(StringView asset, StringView arguments, StringBuilderBase& out) noexcept;
    void Remove(StringView effect, StringView actor, StringBuilderBase& out) noexcept;
    void SetAttribute(StringView attribute, float value, StringView actor,
                      StringBuilderBase& out) noexcept;

private:
    // 명령이 다룰 컴포넌트다.
    struct Target {
        SharedPtr<AbilitySystemState> state;
        ObjectHandle component;
        ObjectHandle actor;
    };

    // 이름으로 고른 능력이나 효과다.
    struct Chosen {
        uint64 serial = 0;
        String name;
    };

    // 읽기를 기다리는 효과다.
    struct PendingEffect {
        AbilityTemplateLease lease;
        // 명령에 적은 에셋이다.
        String asset;
        ObjectHandle component;
        ObjectHandle actor;
        float level = 1.0f;
    };

    enum class Use : uint8 {
        // 보기만 한다.
        Read,
        // 게임을 바꾼다. 규칙을 정하는 쪽에서만 된다.
        Change,
    };

    // 아래 다섯은 찾지 못하면 out에 알리고 비었다.
    Optional<Target> FindTarget(StringView actor, Use use, StringBuilderBase& out) noexcept;
    Optional<Chosen> FindAbility(const Target& target, StringView ability,
                                 StringBuilderBase& out) noexcept;
    Optional<Chosen> FindEffect(const Target& target, StringView effect,
                                StringBuilderBase& out) noexcept;
    // choices에서 text가 가리키는 것이다.
    Optional<Chosen> Choose(const ConsoleChoices& choices, StringView text,
                            StringBuilderBase& out) noexcept;
    // 경로나 id가 asset인 type의 에셋이다. kind는 글에 적을 이름이다. 예: "an ability".
    Optional<AssetId> FindAsset(StringView asset, TypeId type, StringView kind,
                                StringBuilderBase& out) noexcept;

    // ability의 시작 조건을 적는다. 답은 막은 첫 까닭이다. 묻지 못했으면 그것을 적고 비었다.
    Optional<AbilityFailure> Explain(const Target& target, const Chosen& ability,
                                     StringBuilderBase& out) noexcept;
    // 다 읽은 효과를 건다. 반환: 걸었는지다. 대상이 받지 않은 것도 거짓이다.
    bool ApplyLoaded(const PendingEffect& effect, StringBuilderBase& out) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    Array<PendingEffect> pending_;
};

} // namespace detail
} // namespace rocks
