#pragma once

#include <Base/InitializerList.h>
#include <Core/Memory/Allocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <stdio.h>
#include <string.h>

// 명령·쿠킹 단계가 함께 쓰는 관리자 준비다(모듈 안 전용): 옵션 기록 리플렉션 문맥(키 6행). 워커
// 찾기는 공용 FindShaderCompileWorker(ShaderWorkerLocation.h)다.
namespace rocks::shader::compile_support {

// 옵션 기록 리플렉션 문맥이다(RegisterShaderCompilerTypes를 등록한 TypeRegistry). 만든 스레드에서
// 파괴한다.
struct KeyReflection {
    KeyReflection(Allocator& allocator, uint32 contextId) noexcept
        : types(allocator), registration(types, allocator),
          objects(allocator, types, {contextId, 1}), access(objects.OwnerAccess()),
          allocator_(allocator) {
        registered = static_cast<bool>(RegisterShaderCompilerTypes(registration));
    }

    ~KeyReflection() noexcept {
        (void)objects.Shutdown(objects.OwnerAccess());
        (void)registration.Unregister();
        (void)types.Shutdown();
    }

    KeyReflection(const KeyReflection&) = delete;
    KeyReflection& operator=(const KeyReflection&) = delete;

    ShaderKeyReflection Reflection() noexcept {
        return ShaderKeyReflection{&objects, access, &types, &allocator_};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
    bool registered = false;

private:
    Allocator& allocator_;
};

} // namespace rocks::shader::compile_support
