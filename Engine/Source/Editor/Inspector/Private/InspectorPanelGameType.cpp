#include "InspectorPanel.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Inspector/InspectorView.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 게임 타입 Inspector 검사다(Docs/Design/RocksStrata 30장 30.4절 9 ST7e2 — `--self-test-type`).
// 레벨 세션의 타입 Registry(에셋 세션과 같은 것 — 게임 모듈 타입 포함)에서 도구 이름으로 타입을
// 찾고, 콘텐츠를 쓰지 않는 메모리 World의 Level에 Actor 하나와 그 타입 Component를 만든다.
// Inspector 보기에 그 Component를 놓아 그 타입의 필드 행(persistId "타입/범주/필드")이 하나 이상
// 있는지 본다. 이어서 Level을 레벨 본문으로 메모리 안에서 쓰고 다른 객체 Registry로 다시 읽어
// Actor와 Component가 같은 수로 돌아오는지 본다(게임 타입 에셋 열기 — 모르는 타입이면 해석이
// 실패한다). 끝나면 보기를 레벨 선택으로 되돌린다.
namespace rocks::editor {

namespace {

constexpr StringView GameTypeWorldName = "InspectorGameTypeCheck";
constexpr ContextId GameTypeWorldContext{0x49475443ull, 1};
constexpr ContextId GameTypeLoadContext{0x49475443ull, 2};
constexpr double GameTypeFrameSeconds = 1.0 / 60.0;
constexpr double GameTypeMaxFrameSeconds = 0.25;
constexpr uint32 GameTypeMaxSubsteps = 8;
constexpr StringView GameTypeLevelName = "GameTypeCheck";
// persistId 마디 구분자다(InspectorBuilder와 같다 — 29.4절 2).
constexpr StringView GameTypePersistSeparator = "/";

StringView GameTypeViewOf(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

} // namespace

bool InspectorPanel::CheckGameType(StringView toolName) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    TypeRegistry* types = session_.Types();
    if (!expect(types != nullptr, "the level session has a type registry")) {
        return false;
    }

    auto lease = types->AcquireByToolName(Span<const char>(toolName.Data(), toolName.ByteCount()));
    if (!expect(lease.IsOk(), "the given game type is registered")) {
        Log::Error(LogInspector, "The game type '{Type}' is not in the editor type registry",
                   toolName);
        return false;
    }

    const TypeId type = lease.Value().Id();
    auto component = types->IsA(type, ObjectTypeIdOf<Component>());
    if (!expect(component && component.Value(), "the given game type is a component")) {
        return false;
    }

    NamePool names(allocator_);
    if (!expect(names.Initialize().IsOk(), "the game type check name pool starts")) {
        return false;
    }

    bool shown = false;
    usize sourceComponents = 0;
    usize loadedComponents = 0;
    bool loadedOne = false;
    {
        WorldDesc desc;
        desc.name = GameTypeWorldName;
        desc.context = GameTypeWorldContext;
        desc.timeStep = {GameTypeFrameSeconds, GameTypeMaxFrameSeconds, GameTypeMaxSubsteps};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &names;
        auto world = UniquePtr<World>::TryMake(allocator_, allocator_, *types, desc);
        if (!expect(world && world.Value()->Initialize().IsOk(),
                    "the game type check world starts")) {
            (void)names.Shutdown();
            return false;
        }

        World& scene = *world.Value();
        auto level = scene.CreateLevel(GameTypeLevelName);
        SpawnParams params;
        params.level = level ? level.Value() : ObjectHandle{};
        auto actor = level ? scene.SpawnActor(ObjectTypeIdOf<Actor>(), params)
                           : Result<ObjectHandle>::Failure(level.Error());
        auto added = actor ? scene.AddComponent(actor.Value(), type)
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (expect(added.IsOk(), "a component of the given game type is added to an actor")) {
            // Inspector 보기에 놓는다(편집 문서·명령은 이 검사 동안만 산다).
            EditDocuments documents(allocator_);
            EditCommands commands(allocator_, documents);
            WorldDocument document(allocator_, scene);
            const bool started = document.Start().IsOk() && documents.Register(document).IsOk();
            const ObjectHandle targets[] = {added.Value()};
            const bool set =
                started &&
                view_
                    ->SetTargets({.document = &document, .commands = &commands, .objects = targets})
                    .IsOk();
            view_->FlushPending();
            expect(set && view_->IsShowingGrid() && view_->TargetCount() == 1,
                   "the Inspector shows the game type component");
            const TypeSchema& schema = lease.Value().Schema();
            const StringView typeTool =
                GameTypeViewOf(schema.toolName.Size() != 0 ? schema.toolName : schema.name);
            // 스키마 필드는 상속 필드를 펼쳐 싣는다 — base에도 있는 필드는 이 타입이 선언한 것이
            // 아니므로 세지 않는다.
            auto base = schema.baseType != TypeId{}
                            ? types->Acquire(schema.baseType)
                            : Result<TypeLease>::Failure(ErrorCode::NotFound);
            const auto inherited = [&base](const FieldSchema& field) noexcept {
                if (!base) {
                    return false;
                }

                for (const FieldSchema& candidate : base.Value().Schema().fields) {
                    if (candidate.id == field.id) {
                        return true;
                    }
                }

                return false;
            };
            for (const FieldSchema& field : schema.fields) {
                if (inherited(field)) {
                    continue;
                }

                const StringView fieldTool =
                    GameTypeViewOf(field.toolName.Size() != 0 ? field.toolName : field.name);
                String persistId(allocator_);
                const bool built = persistId.TryAppend(typeTool) &&
                                   persistId.TryAppend(GameTypePersistSeparator) &&
                                   persistId.TryAppend(GameTypeViewOf(FieldCategory(field))) &&
                                   persistId.TryAppend(GameTypePersistSeparator) &&
                                   persistId.TryAppend(fieldTool);
                if (built && view_->FindField(persistId.View()).IsValid()) {
                    Log::Info(LogInspector, "The Inspector shows the game type field {Field}",
                              persistId.View());
                    shown = true;
                }
            }

            // 보기를 이 문서에서 떼고 레벨 선택으로 되돌린다.
            view_->ForgetDocument();
            if (started) {
                documents.Unregister(document);
            }

            Follow();
            (void)scene.With<Actor>(actor.Value(), [&sourceComponents](Actor& owner) noexcept {
                sourceComponents = owner.Components().Size();
                return Result<void>::Success();
            });
            // 레벨 본문 메모리 왕복이다(편집 저장과 같은 인코딩 — 파일은 쓰지 않는다).
            LevelBodyEncodeResult body(allocator_);
            const bool encoded =
                EncodeLevelBody(allocator_, scene.Objects(), *types, scene.Access(), level.Value(),
                                LevelSaveConfig::Editor, body)
                    .IsOk();
            if (expect(encoded, "the level with the game type component is encoded")) {
                ObjectRegistry target(allocator_, *types, GameTypeLoadContext);
                {
                    WorldBodyLoadOptions options;
                    options.configuration = ClassDefaultsConfiguration::Editor;
                    auto stage = BeginLevelBody(allocator_, target, *types, target.OwnerAccess(),
                                                body.bytes.View(),
                                                WorldBodyTables{body.description.types.View(),
                                                                body.description.subobjects.View()},
                                                options);
                    if (stage && ValidateWorldBody(*stage.Value()).IsOk()) {
                        ConstructionContext transaction(target, target.OwnerAccess());
                        auto root = CommitLevelBody(*stage.Value(), transaction, {});
                        auto loaded = root ? target.Resolve<Level>(target.OwnerAccess(),
                                                                   root.Value().Handle())
                                           : Result<Borrow<Level>>::Failure(root.Error());
                        if (loaded && loaded.Value().Get().Value()->Actors().Size() == 1) {
                            const ObjectHandle first = loaded.Value().Get().Value()->Actors()[0];
                            auto owner = target.Resolve<Actor>(target.OwnerAccess(), first);
                            if (owner) {
                                loadedComponents = owner.Value().Get().Value()->Components().Size();
                                loadedOne = true;
                            }
                        }
                    }
                }

                (void)target.Shutdown(target.OwnerAccess());
            }
        }

        (void)scene.Shutdown();
    }

    (void)names.Shutdown();
    expect(shown, "the Inspector shows a field of the given game type");
    expect(loadedOne && sourceComponents != 0 && loadedComponents == sourceComponents,
           "the level with the game type component reads back with its components");
    return passed;
}

} // namespace rocks::editor
