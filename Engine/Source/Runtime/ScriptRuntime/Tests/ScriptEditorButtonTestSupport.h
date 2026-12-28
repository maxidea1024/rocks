#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Object/EditorButtons.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include "ScriptRuntimeTestSupport.h"

// `@editorButton` 시험(ScriptEditorButtonTests, ScriptEditorWriteTests)이 함께 쓰는 편집 World
// 모드의 Registry·runtime이다.
namespace rocks::test::script_runtime {

inline constexpr usize ButtonSchemaBytes = 4096;

using ModuleRegisterFunction = Result<void> (*)(ModuleRegistration&, const ModuleLease&) noexcept;

// 타입 등록과 binding schema다(ButtonBench보다 오래 산다).
struct ButtonStage {
    explicit ButtonStage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
    }

    ~ButtonStage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    ButtonStage(const ButtonStage&) = delete;
    ButtonStage& operator=(const ButtonStage&) = delete;

    // 생성된 등록 함수는 시험 파일이 넘긴다(헤더는 모듈 생성 헤더를 포함하지 않는다).
    bool Prepare(ModuleRegisterFunction registerTypes, StringView schemaText) noexcept {
        return registerTypes(registration, {}) && ExpandSchema(types, {}, schemaText, schema);
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<ButtonSchemaBytes> schema;
};

// 컴파일한 모듈 하나다(ButtonBench보다 오래 산다).
struct ButtonModule {
    ButtonModule(Allocator& allocator, ButtonStage& stage, StringView program,
                 StringView manifest) noexcept
        : compiled(allocator),
          module(compiled.Build(stage.schema.View(), program, "Main.spark", manifest)) {
        if (module == nullptr) {
            static_cast<void>(FailWith("compile", compiled.FirstDiagnostic()));
        }
    }

    Compiled compiled;
    const sparks::BytecodeModule* module;
};

// 편집 World 모드의 Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제).
struct ButtonBench {
    ButtonBench(Allocator& allocator, ButtonStage& owner) noexcept
        : memory(allocator), stage(owner), registry(allocator, owner.types, {0x5342, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~ButtonBench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    ButtonBench(const ButtonBench&) = delete;
    ButtonBench& operator=(const ButtonBench&) = delete;

    Result<void> Register(const ButtonModule& program) noexcept {
        auto linked = runtime.AddModule(*program.module, reason);
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        return runtime.RegisterClasses(*linked.Value(), reason);
    }

    // 클래스를 등록하고 편집 World 모드로 바꾼다.
    bool Start(const ButtonModule& program) noexcept {
        if (!Register(program)) {
            return FailWith("register", reason.View());
        }

        runtime.SetEditMode(ScriptEditMode::World);
        return true;
    }

    template <typename T>
    bool Make(TypeId type, RootRef<T>& root) noexcept {
        auto created = registry.NewObject<T>(access, type);
        if (!created) {
            return FailWith("make", ErrorCodeName(created.Error()));
        }

        root = Move(created.Value());
        return true;
    }

    template <typename T>
    EditorButtonOutcome Press(const RootRef<T>& root, Guid button) noexcept {
        return CallEditorButton(registry, access, root.Handle(), button);
    }

    // object의 정수 필드 값이다(읽을 수 없으면 -1).
    int64 ReadInteger(ObjectHandle object, Guid field) noexcept {
        FieldValue value(memory);
        const PathStep step{field};
        auto read =
            PathRead(registry, access, object, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    Result<ScriptReloadReport> Reload(const ButtonModule& program) noexcept {
        reason.Clear();
        const sparks::BytecodeModule* const modules[] = {program.module};
        return runtime.ReloadModules(modules, sparks::VmReloadExecutions::Cancel, reason);
    }

    Allocator& memory;
    ButtonStage& stage;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
};

} // namespace rocks::test::script_runtime
#endif
