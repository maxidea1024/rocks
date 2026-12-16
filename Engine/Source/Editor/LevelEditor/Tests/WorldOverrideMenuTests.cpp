#include "../Private/WorldOverride/DirectorOverride.h"
#include "../Private/WorldOverride/WorldOverrideMenu.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/LocalPlayer.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// World Override 메뉴 시험이다(Docs/Design/RocksStrata 41장 41.6절 1 — WSP1d1): Director 후보
// (GameDirector 자신·파생, 추상·GameDirector 아닌 Actor 제외, 표시 이름 순), override 쓰기(기록
// 하나·제목·undo, 같은 값은 기록 없음, None으로 비움), 대상 없음 거부, 켜짐 조건.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_override_menu_tests_file {

using editor::CollectDirectorClasses;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::DirectorClassChoice;
using editor::DirectorOverrideTitle;
using editor::EditCommands;
using editor::EditDocuments;
using editor::LevelEditorMenuContext;
using editor::OutlinerEditTarget;
using editor::ReadDirectorOverride;
using editor::SetDirectorOverride;
using editor::WorldCommands;
using editor::WorldDocument;
using editor::WorldOverrideMenu;

namespace {

constexpr double OverrideFrameSeconds = 1.0 / 60.0;

// 시험 Director들이다(표시 이름은 도구 이름 — 정렬 순서는 Alpha·Beta·GameDirector).
class BetaOverrideDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(BetaOverrideDirector, GameDirector, 0x6c1f93a27e5d0b48ull,
                      0x8b2e47d1c09a5f36ull)

public:
    explicit BetaOverrideDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }
};

class AlphaOverrideDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(AlphaOverrideDirector, GameDirector, 0x2d84b60f19c7e3a5ull,
                      0x4fa0c95e7b13d682ull)

public:
    explicit AlphaOverrideDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }
};

// C++ 추상이라 Abstract 비트가 선다(NativeClass.h — 목록에서 빠진다).
class AbstractOverrideDirector : public GameDirector {
    ROCKS_NATIVE_TYPE(AbstractOverrideDirector, GameDirector, 0x91e5c2a84d07b63full,
                      0xe36b0d58a2f4917cull)

public:
    explicit AbstractOverrideDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    virtual void Rules() noexcept = 0;
};

// GameDirector가 아닌 Actor다(목록에서 빠진다).
class NotOverrideDirector final : public Actor {
    ROCKS_NATIVE_TYPE(NotOverrideDirector, Actor, 0x5a7d03e9c18b4f62ull, 0xc0f92b6e4d1a8357ull)

public:
    explicit NotOverrideDirector(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 편집 World 하나와 그 문서·명령이다(소멸: 표 해제 → 문서 → World → native 등록 → 모듈 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterGameplayTypes(modules).IsOk();
        registered = registered && Keep(RegisterNativeClass<BetaOverrideDirector>(types)) &&
                     Keep(RegisterNativeClass<AlphaOverrideDirector>(types)) &&
                     Keep(RegisterNativeClass<AbstractOverrideDirector>(types)) &&
                     Keep(RegisterNativeClass<NotOverrideDirector>(types));
        WorldDesc desc;
        desc.name = "WorldOverride";
        desc.context = {0x574f5652ull, 1};
        desc.timeStep = {OverrideFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        // 파생부터 푼다(base 등록은 파생이 있으면 Busy).
        for (usize index = tokenCount; index > 0; --index) {
            CHECK(types.Unregister(tokens[index - 1]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Keep(Result<TypeRegistrationToken> token) noexcept {
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        started = true;
        return true;
    }

    OutlinerEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    CommandHeader Header() const noexcept {
        CommandHeader header;
        header.document = document->Id();
        return header;
    }

    TypeId Current() noexcept {
        auto current = ReadDirectorOverride(*world);
        return current ? current.Value() : TypeId{0xFFull, 0xFFull};
    }

    static constexpr usize MaxTokens = 4;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    TypeRegistrationToken tokens[MaxTokens]{};
    usize tokenCount = 0;
    bool registered = false;
    bool started = false;
};

} // namespace

TEST(WorldOverrideMenu_CollectsDirectorClasses) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    Array<DirectorClassChoice> choices(fixture.allocator);
    // 먼저 든 값은 비운다.
    REQUIRE(choices.TryPushBack(DirectorClassChoice{}));
    REQUIRE(CollectDirectorClasses(fixture.types, choices));
    // GameDirector 자신(UE bShowObjectRootClass)과 구체 파생만, 원문 표시 이름 byte 순이다. 추상
    // 파생과 GameDirector 아닌 Actor는 빠진다.
    REQUIRE(choices.Size() == 3);
    CHECK(choices[0].type == ObjectTypeIdOf<AlphaOverrideDirector>());
    CHECK(choices[1].type == ObjectTypeIdOf<BetaOverrideDirector>());
    CHECK(choices[2].type == ObjectTypeIdOf<GameDirector>());
    for (const DirectorClassChoice& choice : choices) {
        CHECK(!choice.displayName.IsEmpty());
        CHECK(choice.type != ObjectTypeIdOf<AbstractOverrideDirector>());
        CHECK(choice.type != ObjectTypeIdOf<NotOverrideDirector>());
    }

    CHECK(StringView::CompareBytes(choices[0].displayName.SourcePattern(),
                                   choices[1].displayName.SourcePattern()) < 0);
}

TEST(WorldOverrideMenu_SetsOverride) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.world->WorldSettingsActor().IsNull());
    CHECK(fixture.Current() == TypeId{});
    auto& history = fixture.document->History();
    const usize before = history.UndoCount();

    // 고르면 Transaction 하나(제목 "Set Override Director Class")로 쓴다.
    const CommandResult set =
        SetDirectorOverride(fixture.Target(), ObjectTypeIdOf<AlphaOverrideDirector>());
    REQUIRE(set.IsSuccess());
    CHECK(fixture.Current() == ObjectTypeIdOf<AlphaOverrideDirector>());
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == DirectorOverrideTitle);
    CHECK(set.revision == fixture.document->Revision());

    // 같은 값은 기록 없이 성공이다.
    const CommandResult same =
        SetDirectorOverride(fixture.Target(), ObjectTypeIdOf<AlphaOverrideDirector>());
    CHECK(same.IsSuccess() && history.UndoCount() == before + 1);

    // 다른 값·None(빈 TypeId)도 각각 기록 하나다.
    REQUIRE(SetDirectorOverride(fixture.Target(), ObjectTypeIdOf<GameDirector>()).IsSuccess());
    CHECK(fixture.Current() == ObjectTypeIdOf<GameDirector>());
    REQUIRE(SetDirectorOverride(fixture.Target(), TypeId{}).IsSuccess());
    CHECK(fixture.Current() == TypeId{});
    CHECK(history.UndoCount() == before + 3);

    // undo 하나가 한 번 고른 것을 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Current() == ObjectTypeIdOf<GameDirector>());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Current() == TypeId{});
    CHECK(history.UndoCount() == before);

    // GameDirector가 아니어도 Actor 파생이면 필드 형(ClassRef<Actor>)이 받는다 — 거름은 목록 몫이고
    // 값 검사는 맵 열기다(WorldSettings 3장).
    REQUIRE(
        SetDirectorOverride(fixture.Target(), ObjectTypeIdOf<NotOverrideDirector>()).IsSuccess());
    CHECK(fixture.Current() == ObjectTypeIdOf<NotOverrideDirector>());
}

TEST(WorldOverrideMenu_RejectsWithoutTarget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    OutlinerEditTarget missing = fixture.Target();
    missing.document = nullptr;
    const CommandResult noDocument = SetDirectorOverride(missing, ObjectTypeIdOf<GameDirector>());
    CHECK(noDocument.status == CommandStatus::Rejected &&
          noDocument.issue == CommandIssue::UnknownDocument);
    missing = fixture.Target();
    missing.commands = nullptr;
    CHECK(SetDirectorOverride(missing, ObjectTypeIdOf<GameDirector>()).issue ==
          CommandIssue::UnknownDocument);
    CHECK(fixture.Current() == TypeId{});
    // 레벨 편집 문맥이 비면(레벨 세션 없음) 목록 항목은 꺼진다.
    CHECK(!WorldOverrideMenu::CanChoose(LevelEditorMenuContext{}));
}

} // namespace world_override_menu_tests_file

#endif
