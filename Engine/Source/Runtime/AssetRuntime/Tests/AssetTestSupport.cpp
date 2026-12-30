#include "AssetTestSupport.h"

#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>

// AssetEnv의 생성자다. 모듈 타입 등록 함수(모듈 생성 헤더에 선언)를 부르므로 번역 단위에 둔다 —
// 손으로 쓴 헤더는 모듈 생성 헤더를 include하지 않는다(Docs/Design/ReflectionGeneratedSources.ko.md
// 8절).
namespace rocks::asset_test {

Result<void> RegisterAssetTestTypes(ModuleRegistration& modules) noexcept {
    if (auto runtime = RegisterAssetRuntimeTypes(modules); !runtime) {
        return runtime;
    }

    return generated::AssetTestFixtures::RegisterModuleTypes(modules);
}

bool ReadEngineFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    // 이 파일(Engine/Source/Runtime/AssetRuntime/Tests)에서 파일 이름과 디렉터리 넷을 걷어 낸다.
    // __FILE__가 뿌리 기준 상대 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리
    // = 저장소 뿌리).
    constexpr uint32 LevelsBelowEngine = 5;
    constexpr uint64 MaxEngineFileBytes = 1024u * 1024u;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    String path(allocator);
    bool existed = false;
    return path.TryAssign(StringView(source.Data(), cut)).IsOk() &&
           path.TryAppend(relative).IsOk() &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineFileBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

AssetEnv::AssetEnv(NamePool* sharedNames) noexcept
    : types(allocator), modules(types, allocator), names(allocator) {
    registered = RegisterAssetTestTypes(modules).IsOk() && names.Initialize().IsOk();
    RegistryOptions options;
    options.names = sharedNames != nullptr ? sharedNames : &names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                   ContextId{0x4153534554ull, 1}, options);
    auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                    ContextId{0x4153534554ull, 2}, options);
    if (made && other) {
        source = Move(made.Value());
        target = Move(other.Value());
    }
}

} // namespace rocks::asset_test
