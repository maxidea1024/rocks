#pragma once

#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Uri.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/GeneratedPathAccess.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRefs.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>

// 레벨 스크립트에 참조 필드를 넣는 시험의 장면이다(Docs/Design/LevelScript 11.10절 "참조와 이벤트
// 추가"): Sparks 클래스처럼 모듈 경로를 도구 이름으로 가진 레벨 스크립트 클래스와 그 원문, 이름
// 있는 Actor.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_script_test {

inline constexpr StringView StageManifest = "{ name: \"Game\", sparks: 1, profile: \"core\" }";
inline constexpr StringView StageFile = "Scripts/Levels/Maps/Main.spark";
inline constexpr StringView StageSource = "class Main : LevelScript {\n}\n";
inline constexpr StringView StageGateSource =
    "class Main : LevelScript {\n    @edit var Gate: Actor?;\n}\n";
inline constexpr StringView StageClassName = "Levels.Maps.Main.Main";
inline constexpr Guid StageGateId{0x81d3f6a20c574be9ull, 0xa6402f9be1758c3dull};

// 컴파일된 `Levels/Maps/Main.spark`의 Main 대신 쓰는 클래스다. gate는 `@edit var Gate: Actor?`다.
class StageLevelScript final : public LevelScript {
    ROCKS_NATIVE_TYPE(StageLevelScript, LevelScript, 0xd27b5e0194ac4f36ull, 0x8be3170f6d92c45aull)

public:
    explicit StageLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }

    WeakObjectRef<Actor> gate;
};

inline RuntimeFieldOps MakeStageGateOps() noexcept {
    RuntimeFieldOps ops;
    ops.fieldId = StageGateId;
    ops.read =
        +[](const RuntimeFieldOps&, ObjectRegistry& registry, const ObjectAccessContext& access,
            ObjectHandle object, FieldValue& out) noexcept {
            return detail::ReadGeneratedField<StageLevelScript>(registry, access, object,
                                                                &StageLevelScript::gate, out);
        };
    ops.write = +[](ObjectRegistry& registry, const ObjectAccessContext& access,
                    ObjectHandle object, const FieldValue& value) noexcept {
        return detail::WriteGeneratedField<StageLevelScript>(registry, access, object,
                                                             &StageLevelScript::gate, value);
    };
    ops.writeStaged = +[](const RuntimeFieldOps&, ConstructionContext& construction,
                          ObjectHandle object, const FieldValue& value) noexcept {
        return detail::WriteGeneratedStagedField<StageLevelScript>(construction, object,
                                                                   &StageLevelScript::gate, value);
    };
    ops.encode =
        +[](const RuntimeFieldOps&, ObjectRegistry* registry, const ObjectAccessContext& access,
            ObjectHandle object, ArchiveWriter& out, FieldEncodeContext& context) noexcept {
            return detail::EncodeGeneratedField<StageLevelScript>(
                registry, access, object, &StageLevelScript::gate, out, context);
        };
    ops.decode = +[](const RuntimeFieldOps&, ConstructionContext* construction, ObjectHandle object,
                     const FieldView& field, FieldDecodeContext& context) noexcept {
        return detail::DecodeGeneratedField<StageLevelScript>(
            construction, object, &StageLevelScript::gate, field, context);
    };
    ops.path = +[](const RuntimeFieldOps&, detail::PathCursor& cursor) noexcept -> Result<void> {
        return detail::PathClassField<StageLevelScript, ValueKind::WeakObjectReference>(
            cursor, &StageLevelScript::gate);
    };
    return ops;
}

// StageLevelScript를 도구 이름 StageClassName으로 등록한다. withGate가 거짓이면 gate를 스키마에
// 싣지 않는다(필드가 아직 컴파일되지 않은 것과 같다). RegisterNativeClass는 도구 이름과 필드를 더할
// 수 없어 스키마를 직접 만든다.
inline Result<TypeRegistrationToken>
RegisterStageLevelScript(TypeRegistry& types, Allocator& allocator, bool withGate) noexcept {
    using Failed = Result<TypeRegistrationToken>;
    const TypeSchema& base = GeneratedType<LevelScript>::Schema();
    RuntimeTypeOps ops = MakeRuntimeTypeOps<StageLevelScript>();
    const RuntimeTypeOps& baseOps = GeneratedType<LevelScript>::Ops();
    Array<FieldSchema> fields(allocator);
    Array<RuntimeFieldOps> fieldOps(allocator);
    auto copied = fields.TryAppend(base.fields);
    if (copied) {
        copied = fieldOps.TryAppend(baseOps.fields);
    }

    FieldEditorMeta editor;
    editor.exposure = EditExposure::Edit;
    if (copied && withGate) {
        FieldSchema gate;
        gate.id = StageGateId;
        gate.name = {"gate", 4};
        gate.toolName = {"Gate", 4};
        gate.value = {ValueKind::WeakObjectReference, TypeIdOf<Actor>()};
        gate.editor = &editor;
        copied = fields.TryPushBack(gate);
        if (copied) {
            copied = fieldOps.TryPushBack(MakeStageGateOps());
        }
    }

    if (!copied) {
        return Failed::Failure(copied.Error());
    }

    TypeSchema schema;
    schema.id = StageLevelScript::StaticTypeId;
    schema.name = {StageLevelScript::StaticTypeName, sizeof(StageLevelScript::StaticTypeName) - 1};
    schema.toolName = {StageClassName.Data(), StageClassName.ByteCount()};
    schema.version = base.version;
    schema.flags = base.flags & InheritedTypeFlags;
    schema.baseType = TypeIdOf<LevelScript>();
    schema.fields = fields.View();
    schema.editorOnlyFieldIds = base.editorOnlyFieldIds;
    schema.subobjects = base.subobjects;
    schema.subobjectListField = base.subobjectListField;
    schema.subobjectRootField = base.subobjectRootField;
    schema.subobjectAttachField = base.subobjectAttachField;
    schema.interfaces = base.interfaces;
    ops.fields = fieldOps.View();
    ops.events = baseOps.events;
    ops.subobjects = baseOps.subobjects;
    ops.nativeBaseType = NativeTypeKey<LevelScript>();
    ops.completeFieldLayout = baseOps.completeFieldLayout;
    ops.hasStrongReferences = baseOps.hasStrongReferences;
    ops.trace = [](const Object& object, TraceVisitor& visitor) noexcept {
        GeneratedType<LevelScript>::Trace(static_cast<const LevelScript&>(object), visitor);
    };
    return types.Register(schema, Move(ops));
}

struct StageBench {
    explicit StageBench(AssetEnv& env, bool withGate = true) noexcept
        : allocator(env.allocator), types(env.types), bench(env) {
        auto registered = RegisterStageLevelScript(types, allocator, withGate);
        REQUIRE(registered);
        token = registered.Value();
        ready = true;
        REQUIRE(bench.scene.base.MakeDirectory(bench.scene.base.session.Layout().Root(),
                                               "/Scripts/Levels/Maps"));
        bench.AddPackage("Scripts", StageManifest);
        Write(StageSource);
        SetScript(ClassRef<LevelScript>(StageLevelScript::StaticTypeId));
        gate = Spawn("Gate");
    }

    ~StageBench() noexcept {
        if (ready) {
            // 클래스를 쓰는 World가 먼저 끝나야 등록을 뗄 수 있다.
            CHECK(!bench.scene.levels->IsOpen() || bench.scene.levels->Close(true));
            CHECK(types.Unregister(token));
        }
    }

    void Write(StringView text) noexcept {
        REQUIRE(
            bench.scene.base.WriteText(bench.scene.base.session.Layout().Root(), StageFile, text));
    }

    void SetScript(ClassRef<LevelScript> scriptClass) noexcept {
        REQUIRE(bench.scene.levels->StructureCommands()
                    .SetLevelScript(bench.scene.Header(), bench.scene.levels->Level(), scriptClass)
                    .IsSuccess());
    }

    ObjectHandle Spawn(StringView label) noexcept {
        const ObjectHandle actor = bench.scene.Spawn();
        CHECK(!actor.IsNull());
        auto named = bench.Edited().With<Actor>(
            actor, [&](Actor& value) noexcept { CHECK(value.SetLabel(label)); });
        CHECK(named);
        return actor;
    }

    void Destroy(ObjectHandle actor) noexcept {
        const ObjectHandle gone[] = {actor};
        REQUIRE(bench.scene.levels->StructureCommands()
                    .DestroyObjects(bench.scene.Header(), gone)
                    .IsSuccess());
    }

    void Point(ObjectHandle actor) noexcept {
        REQUIRE(bench.Edited().With<StageLevelScript>(
            bench.Script(),
            [&](StageLevelScript& script) noexcept { script.gate = WeakObjectRef<Actor>(actor); }));
    }

    // gate가 가리키는 객체다.
    ObjectHandle Pointed() noexcept {
        auto pointed = bench.Edited().With<StageLevelScript>(
            bench.Script(), [](StageLevelScript& script) noexcept { return script.gate.Handle(); });
        CHECK(pointed);
        return pointed ? pointed.Value() : ObjectHandle{};
    }

    // 마지막으로 연 주소가 command이고, 풀면 part가 들어 있는지다.
    bool Asked(StringView command, StringView part) noexcept {
        const StringView text = bench.launcher.location.View();
        const usize query = text.Find("?", StringComparison::CaseSensitive);
        Array<char> decoded(allocator);
        if (query == StringView::NotFound || !decoded.TryResize(text.ByteCount())) {
            return false;
        }

        auto size = TryPercentDecode(text.SliceBytes(query + 1, text.ByteCount() - query - 1),
                                     decoded.View());
        return size && text.SliceBytes(0, query).EndsWith(command) &&
               StringView(decoded.View().Data(), size.Value())
                   .Contains(part, StringComparison::CaseSensitive);
    }

    Allocator& allocator;
    TypeRegistry& types;
    LevelScriptBench bench;
    TypeRegistrationToken token{};
    ObjectHandle gate{};
    bool ready = false;
};

} // namespace rocks::level_script_test

#endif // ROCKS_WITH_EDITOR_DATA
