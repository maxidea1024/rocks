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
#include <Platform/File.h>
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
// C++ 기반 클래스의 schema와 그 파생 클래스의 원문이다.
inline constexpr StringView StageBaseSchema =
    "{\n  \"format\": 1,\n  \"package\": \"Rocks\",\n  \"module\": \"Stage\",\n"
    "  \"types\": [\n    {\n      \"name\": \"StageBaseLevelScript\",\n"
    "      \"id\": \"5c19e08b73d24fa69e47b2610fd8c35a\",\n      \"kind\": \"object\",\n"
    "      \"base\": \"LevelScript\",\n      \"scriptExtensible\": true,\n"
    "      \"fields\": [\n        {\n          \"name\": \"Gate\",\n"
    "          \"id\": \"81d3f6a20c574be9a6402f9be1758c3d\",\n"
    "          \"type\": \"Actor\"\n        }\n      ]\n    }\n  ]\n}\n";
inline constexpr StringView StageBaseSource = "class Main : StageBaseLevelScript {\n}\n";
inline constexpr StringView StageClassName = "Levels.Maps.Main.Main";
inline constexpr Guid StageGateId{0x81d3f6a20c574be9ull, 0xa6402f9be1758c3dull};

// gate를 어느 클래스의 스키마에 싣는지다.
enum class StageGate : uint8 {
    // 필드가 아직 컴파일되지 않은 것과 같다.
    None,
    // Sparks 원문의 `@edit var Gate: Actor?`다.
    Script,
    // C++ 기반 클래스의 편집할 수 있는 필드다.
    Native
};

// Main의 C++ 기반 클래스다.
class StageBaseLevelScript : public LevelScript {
    ROCKS_NATIVE_TYPE(StageBaseLevelScript, LevelScript, 0x5c19e08b73d24fa6ull,
                      0x9e47b2610fd8c35aull)

public:
    explicit StageBaseLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }

    WeakObjectRef<Actor> gate;
};

// 컴파일된 `Levels/Maps/Main.spark`의 Main 대신 쓰는 클래스다.
class StageLevelScript final : public StageBaseLevelScript {
    ROCKS_NATIVE_TYPE(StageLevelScript, StageBaseLevelScript, 0xd27b5e0194ac4f36ull,
                      0x8be3170f6d92c45aull)

public:
    explicit StageLevelScript(Allocator& allocator) noexcept : StageBaseLevelScript(allocator) {
    }
};

inline RuntimeFieldOps MakeStageGateOps() noexcept {
    RuntimeFieldOps ops;
    ops.fieldId = StageGateId;
    ops.read = +[](const RuntimeFieldOps&, ObjectRegistry& registry,
                   const ObjectAccessContext& access, ObjectHandle object,
                   FieldValue& out) noexcept {
        return detail::ReadGeneratedField<StageBaseLevelScript>(registry, access, object,
                                                                &StageBaseLevelScript::gate, out);
    };
    ops.write = +[](ObjectRegistry& registry, const ObjectAccessContext& access,
                    ObjectHandle object, const FieldValue& value) noexcept {
        return detail::WriteGeneratedField<StageBaseLevelScript>(
            registry, access, object, &StageBaseLevelScript::gate, value);
    };
    ops.writeStaged = +[](const RuntimeFieldOps&, ConstructionContext& construction,
                          ObjectHandle object, const FieldValue& value) noexcept {
        return detail::WriteGeneratedStagedField<StageBaseLevelScript>(
            construction, object, &StageBaseLevelScript::gate, value);
    };
    ops.encode =
        +[](const RuntimeFieldOps&, ObjectRegistry* registry, const ObjectAccessContext& access,
            ObjectHandle object, ArchiveWriter& out, FieldEncodeContext& context) noexcept {
            return detail::EncodeGeneratedField<StageBaseLevelScript>(
                registry, access, object, &StageBaseLevelScript::gate, out, context);
        };
    ops.decode = +[](const RuntimeFieldOps&, ConstructionContext* construction, ObjectHandle object,
                     const FieldView& field, FieldDecodeContext& context) noexcept {
        return detail::DecodeGeneratedField<StageBaseLevelScript>(
            construction, object, &StageBaseLevelScript::gate, field, context);
    };
    ops.path = +[](const RuntimeFieldOps&, detail::PathCursor& cursor) noexcept -> Result<void> {
        return detail::PathClassField<StageBaseLevelScript, ValueKind::WeakObjectReference>(
            cursor, &StageBaseLevelScript::gate);
    };
    return ops;
}

// T를 Base의 파생 클래스로 등록한다. gateName이 비지 않으면 gate를 그 이름으로 스키마에 싣는다.
// toolName이 비면 C++ 클래스다. RegisterNativeClass는 도구 이름과 필드를 더할 수 없어 스키마를 직접
// 만든다.
template <typename T, typename Base>
Result<TypeRegistrationToken> RegisterStageClass(TypeRegistry& types, Allocator& allocator,
                                                 TypeId baseType, StringView toolName,
                                                 StringView gateName) noexcept {
    using Failed = Result<TypeRegistrationToken>;
    const TypeSchema& level = GeneratedType<LevelScript>::Schema();
    const RuntimeTypeOps& levelOps = GeneratedType<LevelScript>::Ops();
    RuntimeTypeOps ops = MakeRuntimeTypeOps<T>();
    Array<FieldSchema> fields(allocator);
    Array<RuntimeFieldOps> fieldOps(allocator);
    auto copied = fields.TryAppend(level.fields);
    if (copied) {
        copied = fieldOps.TryAppend(levelOps.fields);
    }

    FieldEditorMeta editor;
    editor.exposure = EditExposure::Edit;
    if (copied && !gateName.IsEmpty()) {
        FieldSchema gate;
        gate.id = StageGateId;
        gate.name = {"gate", 4};
        gate.toolName = {gateName.Data(), gateName.ByteCount()};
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
    schema.id = T::StaticTypeId;
    schema.name = {T::StaticTypeName, sizeof(T::StaticTypeName) - 1};
    schema.toolName = {toolName.Data(), toolName.ByteCount()};
    schema.version = level.version;
    schema.flags = level.flags & InheritedTypeFlags;
    schema.baseType = baseType;
    schema.fields = fields.View();
    schema.editorOnlyFieldIds = level.editorOnlyFieldIds;
    schema.subobjects = level.subobjects;
    schema.subobjectListField = level.subobjectListField;
    schema.subobjectRootField = level.subobjectRootField;
    schema.subobjectAttachField = level.subobjectAttachField;
    schema.interfaces = level.interfaces;
    ops.fields = fieldOps.View();
    ops.events = levelOps.events;
    ops.subobjects = levelOps.subobjects;
    ops.nativeBaseType = NativeTypeKey<Base>();
    ops.completeFieldLayout = levelOps.completeFieldLayout;
    ops.hasStrongReferences = levelOps.hasStrongReferences;
    ops.trace = [](const Object& object, TraceVisitor& visitor) noexcept {
        GeneratedType<LevelScript>::Trace(static_cast<const LevelScript&>(object), visitor);
    };
    return types.Register(schema, Move(ops));
}

struct StageBench {
    explicit StageBench(AssetEnv& env, StageGate where = StageGate::Script) noexcept
        : allocator(env.allocator), types(env.types), bench(env) {
        auto base = RegisterStageClass<StageBaseLevelScript, LevelScript>(
            types, allocator, TypeIdOf<LevelScript>(), {},
            where == StageGate::Native ? StringView("gate") : StringView());
        REQUIRE(base);
        baseToken = base.Value();
        auto registered = RegisterStageClass<StageLevelScript, StageBaseLevelScript>(
            types, allocator, StageBaseLevelScript::StaticTypeId, StageClassName,
            where == StageGate::Script   ? StringView("Gate")
            : where == StageGate::Native ? StringView("gate")
                                         : StringView());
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
            CHECK(types.Unregister(baseToken));
        }
    }

    void Write(StringView text) noexcept {
        REQUIRE(
            bench.scene.base.WriteText(bench.scene.base.session.Layout().Root(), StageFile, text));
    }

    // C++ 기반 클래스를 Sparks에 알린다.
    void ExposeBase() noexcept {
        const StringView root = bench.scene.base.session.Layout().Root();
        REQUIRE(bench.scene.base.MakeDirectory(root, "/Schema"));
        REQUIRE(bench.scene.base.WriteText(root, "Schema/Stage.sparkbind.json", StageBaseSchema));
        REQUIRE(bench.sparks.schemas.TryPushBack(bench.PathOf("Schema")));
    }

    void RemoveSource() noexcept {
        const String path = bench.PathOf(StageFile);
        REQUIRE(platform::PhysicalFileSystem().Delete(path.View().Data(), path.ByteCount()));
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
    TypeRegistrationToken baseToken{};
    TypeRegistrationToken token{};
    ObjectHandle gate{};
    bool ready = false;
};

} // namespace rocks::level_script_test

#endif // ROCKS_WITH_EDITOR_DATA
