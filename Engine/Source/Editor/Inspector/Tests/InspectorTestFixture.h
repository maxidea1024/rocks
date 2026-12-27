#pragma once

#include "../Private/InspectorSource.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Catalog.h>
#include <Localization/CultureTag.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/InspectorFixture.generated.h>

// Inspector 시험 공용 준비다(Docs/Design/RocksStrata 29.5절): 편집 World 하나, 그 문서(문서 표에
// 등록)와 편집 명령, 시험 Actor 타입.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::inspector_test_fixture {

inline constexpr double FrameSeconds = 1.0 / 60.0;

// WorldTestFixtures 모듈 타입(과 의존 모듈 타입)을 modules에 등록한다(모듈 생성 헤더는 손으로 쓴
// 헤더가 include하지 않는다 — 정의는 InspectorTestFixture.cpp). 오류는 생성 등록 함수의 것이다.
Result<void> RegisterInspectorFixtureTypes(ModuleRegistration& modules) noexcept;

class InspectorActor final : public Actor {
    ROCKS_NATIVE_TYPE(InspectorActor, Actor, 0x5d0f2a7c94e13b68ull, 0xb2c6e41f08a97d35ull)

public:
    explicit InspectorActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 소멸: 문서 등록 해제 → 편집 명령 → 문서 → World → 등록 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), names(allocator), documents(allocator),
          commands(allocator, documents) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterInspectorFixtureTypes(modules).IsOk();
        auto token = RegisterNativeClass<InspectorActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "InspectorSource";
        desc.context = {0x494e5350ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<editor::WorldDocument>::TryMake(allocator, allocator, *world);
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
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk()) {
            return false;
        }

        started = documents.Register(*document).IsOk();
        return started;
    }

    editor::TransactionHistory& History() noexcept {
        return document->History();
    }

    // 문서·편집 명령과 함께 넘기는 대상이다(commands 없이 보려면 직접 만든다).
    editor::InspectorTargets Targets(Span<const ObjectHandle> objects) noexcept {
        return {.document = document.Get(), .commands = &commands, .objects = objects};
    }

    template <class T>
    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<InspectorActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<T>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<world_fixture::InspectorProbeComponent>(
            probe, [&](world_fixture::InspectorProbeComponent& value) noexcept {
                body(value);
                return Result<void>::Success();
            });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    // 대상 Registry의 이름 pool이다(Name 값 칸 — World보다 오래 산다).
    NamePool names;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    UniquePtr<editor::WorldDocument> document;
    editor::EditDocuments documents;
    editor::EditCommands commands;
    ObjectHandle lastActor{};
};

// 시험 셰이퍼다: 코드 포인트마다 폭 InspectorTestGlyphAdvance인 클러스터 하나(값 칸 글자 —
// 굵기·양식은 무시).
inline constexpr float InspectorTestGlyphAdvance = 7.0f;

class InspectorTestShaper final : public ui::TextShaper {
public:
    explicit InspectorTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return Shape(label, Text::FromValue(resolved), style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            const bool continuation = (static_cast<uint8>(plain.Data()[i]) & 0xC0) == 0x80;
            if (continuation && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = i + 1;
                continue;
            }

            if (auto added =
                    clusters.TryPushBack({.byteEnd = i + 1, .advance = InspectorTestGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

inline ui::PropertyGridItem Describe(const editor::InspectorSource& source, uint64 key) noexcept {
    ui::PropertyGridItem item;
    CHECK(source.Describe(key, item));
    return item;
}

// 시험 catalog 하나짜리 "de" 해석 문맥이다(Docs/Design/Localization 6.2절 LZ5a3b1 — 행 이름 번역
// 시험). 만들지 못하면 Fatal이다.
inline TextContextSnapshot GermanTextContext(Span<const CatalogEntry> entries) noexcept {
    auto catalog = CatalogSnapshot::Create("de", 1, entries);
    if (!catalog) {
        platform::Fatal("The Inspector test catalog could not be created");
    }

    auto culture = CultureTag::Parse("de");
    if (!culture) {
        platform::Fatal("The Inspector test culture could not be parsed");
    }

    auto context = TextContextSnapshot::Create(culture.Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    if (!context) {
        platform::Fatal("The Inspector test text context could not be created");
    }

    return Move(context.Value());
}

// 정한 문맥 하나를 주는 공급자다(알림은 보내지 않는다). TextContextProviderScope로 설치해 목록
// 순서처럼 기본 공급자를 읽는 코드를 그 언어로 본다.
class FixedTextContextProvider final : public TextContextProvider {
public:
    explicit FixedTextContextProvider(TextContextSnapshot context) noexcept
        : changed_(allocator_), context_(Move(context)) {
    }

    // 다음 Acquire부터 context를 준다(알림 없이 — Application은 프레임마다 Acquire한다).
    void Set(TextContextSnapshot context) noexcept {
        context_ = Move(context);
    }

    TextContextSnapshot Acquire() const noexcept override {
        return context_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

private:
    SystemAllocator allocator_;
    MulticastDelegate<void(uint64)> changed_;
    TextContextSnapshot context_;
};

// pseudo 언어 문맥이다(Docs/Design/Localization 8.5절 — 원문 문구가 `[...]` 꼴로 보인다, LZ5a3d).
// 만들지 못하면 Fatal이다.
inline TextContextSnapshot PseudoTextContext() noexcept {
    auto culture = CultureTag::Parse("pseudo");
    if (!culture) {
        platform::Fatal("The Inspector test pseudo culture could not be parsed");
    }

    auto context = TextContextSnapshot::Create(culture.Value(), Span<const CatalogSnapshot>());
    if (!context) {
        platform::Fatal("The Inspector test pseudo text context could not be created");
    }

    return Move(context.Value());
}

// text를 context로 푼 글자다(풀지 못하면 CHECK 실패와 빈 글자).
inline String ShownText(const Text& text, const TextContextSnapshot& context,
                        Allocator& allocator) noexcept {
    String out(allocator);
    auto shown = ResolveText(text, context);
    CHECK(shown.IsOk());
    if (shown) {
        CHECK(out.TryAssign(shown.Value().value.View()).IsOk());
    }

    return out;
}

} // namespace rocks::inspector_test_fixture

#endif
