#include "PlumeModuleBench.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/NodeGraphModule.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

// PU4f1c2 엔진 패키지 검사다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md
// "자리와 고정 id", 시험 목록 06.12.14절): 커밋한 저장소 패키지(Engine/Content/Plume/...rasset)가
// 고정 id 표와 같은 에셋 id이고, 가져오기 기록이 지금 임포터 이름·판과 지금 원본(Engine 루트 경로·
// 크기·SHA-256)을 가리키며, 패키지를 열어 읽은 노출 버전 그래프(배치 포함)가 원본을 새로 가져온
// 그래프와 정규 dump로 같다. 원본만 고치고 다시 가져오지 않거나 형식·임포터 판이 올라 낡은 패키지는
// 실패한다(다시 만들기는 asset-import 같은 명령 — 6.12.13절).
namespace rocks::plume_cook_test {

namespace {

constexpr StringView EnginePackageMountPrefix = "/Engine/";
constexpr StringView EnginePackageContentFolder = "Content/";
constexpr StringView EnginePackagePlumeFolder = "Content/Plume";
constexpr StringView EnginePackageExtension = ".rasset";
constexpr StringView EnginePackageSourceRoot = "Engine";
constexpr StringView EnginePackageSourceRole = DefaultImportSourceRole;
constexpr ContextId EnginePackageRegistryContext{0x504c554d4550414bull, 1};

// 패키지를 열 Registry 환경이다(패키지 정책 — AssetRuntime·NodeGraph·Plume 타입). 그래프 dump는
// 이름 글자로 쓰므로 가져오기 틀(ScriptEnv)과 이름 pool이 달라도 비교할 수 있다.
struct EnginePackageEnv {
    EnginePackageEnv() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterAssetRuntimeTypes(modules).IsOk() &&
                     nodegraph::RegisterNodeGraphTypes(modules).IsOk() && RegisterPlumeTypes(modules).IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       EnginePackageRegistryContext, options);
        if (made) {
            registry = Move(made.Value());
        }
    }

    ~EnginePackageEnv() {
        if (registry.Get() != nullptr) {
            CHECK(static_cast<bool>(registry->Shutdown(registry->OwnerAccess())));
        }

        registry.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() const noexcept {
        return registered && registry.Get() != nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
    UniquePtr<ObjectRegistry> registry;
};

// 패키지 경로(/Engine/<경로>)의 저장소 파일(Content/<경로>.rasset — Engine 기준)이다.
bool EnginePackageFile(StringView packagePath, String& out) noexcept {
    if (!packagePath.StartsWith(EnginePackageMountPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const usize skip = EnginePackageMountPrefix.ByteCount();
    return out.TryAssign(EnginePackageContentFolder).IsOk() &&
           out.TryAppend(StringView(packagePath.Data() + skip, packagePath.ByteCount() - skip))
               .IsOk() &&
           out.TryAppend(EnginePackageExtension).IsOk();
}

// version의 그래프·배치 정규 dump(레코드는 byte)다.
bool EnginePackageGraphText(Allocator& allocator, NamePool& names, ObjectRegistry& registry,
                            const PlumeScriptVersion& version, String& out) noexcept {
    StringBuilder<> text(allocator);
    nodegraph::GraphTextContext context(allocator, names, registry, registry.OwnerAccess());
    nodegraph::GraphTextWriteOptions options;
    options.records = true;
    return nodegraph::WriteGraphDocumentJson(context, version.graph, &version.graphLayout, options,
                                             text)
               .IsOk() &&
           out.TryAssign(text.View()).IsOk();
}

// 커밋한 패키지 하나를 열어 표의 줄 entry·새로 가져온 버전 fresh와 대조한다.
void EnginePackageCheck(const PlumeEngineScriptEntry& entry, ModuleBench& bench,
                        usize index) noexcept {
    EnginePackageEnv env;
    REQUIRE(env.Ready());
    String file(env.allocator);
    REQUIRE(EnginePackageFile(entry.packagePath, file));
    Array<uint8> bytes(env.allocator);
    REQUIRE(BenchReadEngineFile(file.View(), env.allocator, bytes));

    PackageLoadOptions options;
    options.read.expectedKind = PackageKind::Editor;
    options.read.engineVersion = build::CurrentEngineVersion();
    PackageLoadState state(env.allocator, *env.registry, env.types, env.registry->OwnerAccess(),
                           options);
    AssetDiagnostic failure;
    REQUIRE(static_cast<bool>(state.Prepare(Move(bytes), &failure)));
    CHECK(!state.IsReadOnly());
    CHECK(state.Id() == entry.id);

    // 가져오기 기록: 지금 임포터 이름·판, 원본 하나(Engine 루트 상대 경로 = 표), 그 크기·해시가 지금
    // 원본과 같음.
    REQUIRE(!state.Contents().importRecord.IsEmpty());
    auto record = ReadImportRecord(env.allocator, entry.id, state.Contents().importRecord);
    REQUIRE(static_cast<bool>(record));
    const ImportRecord& import = record.Value();
    CHECK(import.OwnedBy(entry.id));
    CHECK(import.importerName.View() == PlumeScriptSourceImporterName);
    CHECK(import.importerVersion == PlumeScriptSourceImporterVersion);
    REQUIRE(import.sources.Size() == 1);
    const ImportSource& source = import.sources[0];
    CHECK(source.role.View() == EnginePackageSourceRole);
    CHECK(source.root.View() == EnginePackageSourceRoot);
    CHECK(source.relativePath.View() == entry.sourcePath);
    String sourceFile(env.allocator);
    REQUIRE(BenchEnginePath(entry.sourcePath, sourceFile));
    Array<uint8> buffer(env.allocator);
    REQUIRE(buffer.TryResize(ImportStatusReadBytes).IsOk());
    ErrorCode error = ErrorCode::None;
    CHECK(CheckImportSource(platform::PhysicalFileSystem(), sourceFile.View(), source.bytes,
                            source.hash, buffer.View(), error) == AssetDiagnosticCode::None);
    CHECK(error == ErrorCode::None);

    // 패키지 객체를 열어 노출 버전 그래프를 새로 가져온 그래프와 비교한다.
    ConstructionContext transaction(*env.registry, env.registry->OwnerAccess());
    PackageLoadState* states[] = {&state};
    ObjectHandle packages[1];
    REQUIRE(static_cast<bool>(InstantiatePackages(transaction, states, nullptr, packages, &failure)));
    RootRef<Object> roots[1];
    REQUIRE(static_cast<bool>(transaction.Commit(packages, roots)));
    auto representative =
        env.registry->FindChild(env.registry->OwnerAccess(), packages[0], "");
    REQUIRE(static_cast<bool>(representative));
    ObjectHandle versionHandle{};
    {
        auto script = env.registry->Resolve<PlumeScript>(env.registry->OwnerAccess(),
                                                          representative.Value());
        REQUIRE(static_cast<bool>(script));
        auto value = script.Value().Get();
        REQUIRE(static_cast<bool>(value));
        CHECK(value.Value()->exposedVersion == entry.versionId);
        REQUIRE(value.Value()->versions.Size() == 1);
        versionHandle = value.Value()->versions[0];
    }

    auto version =
        env.registry->Resolve<PlumeScriptVersion>(env.registry->OwnerAccess(), versionHandle);
    REQUIRE(static_cast<bool>(version));
    auto loaded = version.Value().Get();
    REQUIRE(static_cast<bool>(loaded));
    CHECK(loaded.Value()->version.id == entry.versionId);
    String stored(env.allocator);
    String fresh(env.allocator);
    REQUIRE(EnginePackageGraphText(env.allocator, env.names, *env.registry, *loaded.Value(),
                                   stored));
    REQUIRE(EnginePackageGraphText(bench.env.allocator, bench.env.names, bench.env.objects,
                                   bench.Version(index), fresh));
    CHECK(stored.View() == fresh.View());
}

} // namespace

// Content/Plume 아래(하위 폴더 포함) 모든 패키지가 표의 패키지이고 표의 모든 패키지가 그 목록에
// 있다(표에 없는 엔진 Plume 패키지·지우지 않은 옛 패키지가 없다).
TEST(PlumeCook_EnginePackageList) {
    SystemAllocator allocator;
    Array<String> packages(allocator);
    REQUIRE(BenchListEngineFiles(EnginePackagePlumeFolder, EnginePackageExtension, allocator,
                                 packages));
    CHECK(packages.Size() == sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]));
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        String file(allocator);
        REQUIRE(EnginePackageFile(entry.packagePath, file));
        bool listed = false;
        for (const String& package : packages) {
            listed = listed || package.View() == file.View();
        }

        CHECK(listed);
    }
}

// 표의 줄마다 커밋한 패키지가 지금 원본·임포터와 같다(에셋 id·가져오기 기록·그래프).
TEST(PlumeCook_EnginePackagesCurrent) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (usize index = 0; index < bench.Count(); ++index) {
        EnginePackageCheck(PlumeEngineScripts[index], bench, index);
    }
}

// 패키지 경로가 /Engine/ mount 밖이면 저장소 파일 경로를 만들지 않는다.
TEST(PlumeCook_EnginePackageFileRejectsOtherMount) {
    SystemAllocator allocator;
    String file(allocator);
    CHECK(!EnginePackageFile("/Game/Plume/Modules/Update/Forces/GravityForce", file));
    CHECK(EnginePackageFile(PlumeEngineScripts[0].packagePath, file));
    CHECK(file.View() == "Content/Plume/Modules/Update/Forces/GravityForce.rasset");
}

} // namespace rocks::plume_cook_test
