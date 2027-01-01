#include "PlumeModuleBench.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodeGraphModule.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Plume/PlumeAssetVersion.generated.h>
#include <Plume/PlumeAssetVersion.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeInputRename.generated.h>
#include <Plume/PlumeInputRename.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeModuleDependency.generated.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f1c2 엔진 패키지 검사다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md
// "자리와 고정 id", 시험 목록 06.12.14절): 커밋한 저장소 패키지(Engine/Content/Plume/...rasset)가
// 고정 id 표와 같은 에셋 id이고, 가져오기 기록이 지금 임포터 이름·판과 지금 원본(Engine 루트 경로·
// 크기·SHA-256)을 가리키며, 타입 판이 지금 등록 판과 같고(커스텀 버전 없음), 패키지를 열어 읽은
// 스크립트·노출 버전 칸(Text는 형태·id·원문까지)과 그래프(배치 포함 — 정규 dump)가 원본을 새로
// 가져온 것과 같다. 원본만 고치고 다시 가져오지 않거나 형식·임포터 판이 올라 낡은 패키지는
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

// 패키지를 열 Registry 환경이다(패키지 정책 — AssetRuntime·NodeGraph·Plume 타입과, 메시 표본
// 원본 포트 기본값의 EnginePlume 포트 객체 타입 — World 타입 위). 그래프 dump는
// 이름 글자로 쓰므로 가져오기 틀(ScriptEnv)과 이름 pool이 달라도 비교할 수 있다.
struct EnginePackageEnv {
    // shared가 있으면 그 이름 pool을 쓴다(포트 기본값 객체의 Name 칸을 새로 가져온 객체와
    // Equals로 견주려면 pool이 같아야 한다 — shared는 이 환경보다 오래 산다).
    explicit EnginePackageEnv(NamePool* shared = nullptr) noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          pool(shared != nullptr ? shared : &names) {
        registered = (shared != nullptr || names.Initialize().IsOk()) &&
                     RegisterAssetRuntimeTypes(modules).IsOk() &&
                     nodegraph::RegisterNodeGraphTypes(modules).IsOk() &&
                     RegisterPlumeTypes(modules).IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterEnginePlumeTypes(modules).IsOk();
        RegistryOptions options;
        options.names = pool;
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
    // registry가 쓰는 이름 pool이다(names이거나 생성자의 shared).
    NamePool* pool;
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

// 비교하는 칸 수다(스키마 필드 수 — 칸이 늘면 시험이 실패해 비교를 더하게 한다).
constexpr usize EnginePackageScriptFields = 5;
constexpr usize EnginePackageVersionFields = 24;
constexpr usize EnginePackageAssetVersionFields = 4;
constexpr usize EnginePackageDependencyFields = 6;
constexpr usize EnginePackageRenameFields = 2;
constexpr usize EnginePackageVariableFields = 4;

// 두 pool의 Name이 같은 글자인가(패키지 Registry와 가져오기 틀은 이름 pool이 다르다).
bool EnginePackageNameSame(NamePool& leftNames, Name left, NamePool& rightNames,
                           Name right) noexcept {
    auto leftLease = leftNames.Acquire(left);
    auto rightLease = rightNames.Acquire(right);
    return leftLease && rightLease && leftLease.Value().View() == rightLease.Value().View();
}

// T가 선언한 필드 수다(스키마 필드 표는 base 표를 앞에 펼쳐 싣으므로 base 수를 뺀다 — 등록되지
// 않았으면 0).
template <class T>
usize EnginePackageFieldCount(TypeRegistry& types, TypeKind kind) noexcept {
    auto lease = kind == TypeKind::Class ? types.Acquire(GeneratedType<T>::Id())
                                         : types.AcquireValueType(GeneratedType<T>::Id(), kind);
    if (!lease) {
        return 0;
    }

    const TypeSchema& schema = lease.Value().Schema();
    usize inherited = 0;
    if (schema.baseType != TypeId{}) {
        auto base = types.Acquire(schema.baseType);
        if (!base) {
            return 0;
        }

        inherited = base.Value().Schema().fields.Size();
    }

    return schema.fields.Size() - inherited;
}

// 비교한 칸 목록이 지금 스키마와 같은 수인가(칸을 더하면 여기서 실패한다).
void EnginePackageFieldsCovered(TypeRegistry& types) noexcept {
    CHECK(EnginePackageFieldCount<PlumeScript>(types, TypeKind::Class) ==
          EnginePackageScriptFields);
    CHECK(EnginePackageFieldCount<PlumeScriptVersion>(types, TypeKind::Class) ==
          EnginePackageVersionFields);
    CHECK(EnginePackageFieldCount<PlumeAssetVersion>(types, TypeKind::Struct) ==
          EnginePackageAssetVersionFields);
    CHECK(EnginePackageFieldCount<PlumeModuleDependency>(types, TypeKind::Struct) ==
          EnginePackageDependencyFields);
    CHECK(EnginePackageFieldCount<PlumeInputRename>(types, TypeKind::Struct) ==
          EnginePackageRenameFields);
    CHECK(EnginePackageFieldCount<PlumeScriptVariable>(types, TypeKind::Struct) ==
          EnginePackageVariableFields);
}

// 패키지 Summary의 타입 판이 모두 지금 등록 판과 같고 커스텀 버전이 없다(엔진 Plume 패키지는
// 커스텀 버전을 쓰지 않는다 — 실린 타입(NodeGraph·AssetRuntime 포함)의 판이 오르면 asset-import로
// 다시 만든다, 6.12.13절). 어긋나면 타입 이름·두 판·다시 만드는 명령을 실패 메시지로 남긴다.
void EnginePackageVersionsCurrent(TypeRegistry& types, const PackageContents& contents,
                                  const PlumeEngineScriptEntry& entry) noexcept {
    CHECK(!contents.summary.types.IsEmpty());
    for (const PackageTypeVersion& row : contents.summary.types) {
        auto lease = types.Acquire(row.type);
        CHECK(static_cast<bool>(lease));
        if (!lease || lease.Value().Schema().version == row.version) {
            continue;
        }

        const TypeSchema& schema = lease.Value().Schema();
        SystemAllocator allocator;
        StringBuilder<> message(allocator);
        message.AppendFormat(
            "Engine package {} stores type {} at schema version {} but the registered version is "
            "{}; rebuild it from the repository root with: asset-import {} Engine/{} --asset-id={}",
            entry.packagePath, StringView(schema.name.Data(), schema.name.Size()), row.version,
            schema.version, entry.packagePath, entry.sourcePath, entry.id);
        test::RecordFailure(message.CString(), __FILE__, __LINE__);
    }

    CHECK(contents.summary.customVersions.IsEmpty());
}

// 포트 객체 둘(서로 다른 Registry)이 같은 class이고 값이 같은가(Equals — LUT를 뺀 모든 칸, PUD275).
bool EnginePackagePortSame(ObjectRegistry& storedObjects, ObjectHandle stored,
                           ObjectRegistry& freshObjects, ObjectHandle fresh) noexcept {
    const ObjectAccessContext storedAccess = storedObjects.OwnerAccess();
    const ObjectAccessContext freshAccess = freshObjects.OwnerAccess();
    auto storedType = storedObjects.AcquireType(storedAccess, stored);
    auto freshType = freshObjects.AcquireType(freshAccess, fresh);
    if (!storedType || !freshType || storedType.Value().Id() != freshType.Value().Id()) {
        return false;
    }

    auto left = storedObjects.Resolve<PlumeDataPort>(storedAccess, stored);
    auto right = freshObjects.Resolve<PlumeDataPort>(freshAccess, fresh);
    if (!left || !right) {
        return false;
    }

    auto leftValue = left.Value().Get();
    auto rightValue = right.Value().Get();
    return leftValue && rightValue && leftValue.Value()->Equals(*rightValue.Value());
}

// 패키지 버전 객체 stored의 그래프 밖 칸이 새로 가져온 fresh와 같다(Text는 형태·id·원문까지, 포트
// 기본값은 노드 차례·객체 class·값).
void EnginePackageVersionSame(const PlumeScriptVersion& stored, NamePool& storedNames,
                              ObjectRegistry& storedObjects, const PlumeScriptVersion& fresh,
                              NamePool& freshNames, ObjectRegistry& freshObjects) noexcept {
    CHECK(stored.version.major == fresh.version.major);
    CHECK(stored.version.minor == fresh.version.minor);
    CHECK(stored.version.id == fresh.version.id);
    CHECK(stored.version.visibleInVersionSelector == fresh.version.visibleInVersionSelector);
    CHECK(stored.changeNote.IsIdentical(fresh.changeNote));
    CHECK(stored.deprecated == fresh.deprecated);
    CHECK(stored.deprecationRecommendation == fresh.deprecationRecommendation);
    CHECK(stored.category.IsIdentical(fresh.category));
    CHECK(stored.description.IsIdentical(fresh.description));
    CHECK(stored.keywords.IsIdentical(fresh.keywords));
    CHECK(stored.deprecationNote.IsIdentical(fresh.deprecationNote));
    CHECK(stored.experimental == fresh.experimental);
    CHECK(stored.experimentalNote.IsIdentical(fresh.experimentalNote));
    CHECK(stored.usageNote.IsIdentical(fresh.usageNote));
    CHECK(stored.libraryVisibility == fresh.libraryVisibility);
    CHECK(stored.suggested == fresh.suggested);
    CHECK(stored.moduleUsageMask == fresh.moduleUsageMask);
    REQUIRE(stored.moduleDependencies.Size() == fresh.moduleDependencies.Size());
    for (usize index = 0; index < stored.moduleDependencies.Size(); ++index) {
        const PlumeModuleDependency& left = stored.moduleDependencies[index];
        const PlumeModuleDependency& right = fresh.moduleDependencies[index];
        CHECK(EnginePackageNameSame(storedNames, left.id, freshNames, right.id));
        CHECK(left.type == right.type);
        CHECK(left.scriptConstraint == right.scriptConstraint);
        CHECK(left.requiredVersion.View() == right.requiredVersion.View());
        CHECK(left.evaluateUsageMask == right.evaluateUsageMask);
        CHECK(left.description.IsIdentical(right.description));
    }

    REQUIRE(stored.providedDependencies.Size() == fresh.providedDependencies.Size());
    for (usize index = 0; index < stored.providedDependencies.Size(); ++index) {
        CHECK(EnginePackageNameSame(storedNames, stored.providedDependencies[index], freshNames,
                                    fresh.providedDependencies[index]));
    }

    CHECK(EnginePackageNameSame(storedNames, stored.conversionUtility, freshNames,
                                fresh.conversionUtility));
    REQUIRE(stored.inputRenames.Size() == fresh.inputRenames.Size());
    for (usize index = 0; index < stored.inputRenames.Size(); ++index) {
        CHECK(EnginePackageNameSame(storedNames, stored.inputRenames[index].from, freshNames,
                                    fresh.inputRenames[index].from));
        CHECK(EnginePackageNameSame(storedNames, stored.inputRenames[index].to, freshNames,
                                    fresh.inputRenames[index].to));
    }

    REQUIRE(stored.inlineFormat.Size() == fresh.inlineFormat.Size());
    for (usize index = 0; index < stored.inlineFormat.Size(); ++index) {
        CHECK(stored.inlineFormat[index].View() == fresh.inlineFormat[index].View());
    }

    CHECK(stored.numericOutputTypeSelection == fresh.numericOutputTypeSelection);
    REQUIRE(stored.variables.Size() == fresh.variables.Size());
    for (usize index = 0; index < stored.variables.Size(); ++index) {
        const PlumeScriptVariable& left = stored.variables[index];
        const PlumeScriptVariable& right = fresh.variables[index];
        CHECK(EnginePackageNameSame(storedNames, left.name, freshNames, right.name));
        CHECK(EnginePackageNameSame(storedNames, left.type, freshNames, right.type));
        CHECK(left.defaultMode == right.defaultMode);
        CHECK(EnginePackageNameSame(storedNames, left.defaultBinding, freshNames,
                                    right.defaultBinding));
    }

    // 포트 기본값 표: 원소 수, 노드 차례, 포트 객체 class·값이다(PU8e3 — 09.11.12절).
    REQUIRE(stored.portDefaults.Size() == fresh.portDefaults.Size());
    for (usize index = 0; index < stored.portDefaults.Size(); ++index) {
        CHECK(stored.portDefaults[index].node == fresh.portDefaults[index].node);
        CHECK(EnginePackagePortSame(storedObjects, stored.portDefaults[index].port.Handle(),
                                    freshObjects, fresh.portDefaults[index].port.Handle()));
    }
}

// 낡은 패키지를 찾게 그래프 dump의 처음 다른 줄(저장·새로 가져옴)을 stderr에 남긴다.
void EnginePackagePrintDifference(StringView package, StringView stored,
                                  StringView fresh) noexcept {
    const usize shorter =
        stored.ByteCount() < fresh.ByteCount() ? stored.ByteCount() : fresh.ByteCount();
    usize at = 0;
    while (at < shorter && stored.Data()[at] == fresh.Data()[at]) {
        ++at;
    }

    usize lineStart = at;
    while (lineStart > 0 && stored.Data()[lineStart - 1] != '\n') {
        --lineStart;
    }

    const auto lineEnd = [lineStart](StringView text) noexcept {
        usize end = lineStart;
        while (end < text.ByteCount() && text.Data()[end] != '\n') {
            ++end;
        }

        return end;
    };

    const usize storedEnd = lineEnd(stored);
    const usize freshEnd = lineEnd(fresh);
    fprintf(stderr, "%.*s graph differs at byte %u\n  stored: %.*s\n  fresh:  %.*s\n",
            static_cast<int>(package.ByteCount()), package.Data(), static_cast<uint32>(at),
            static_cast<int>(storedEnd - lineStart), stored.Data() + lineStart,
            static_cast<int>(freshEnd - lineStart), fresh.Data() + lineStart);
}

// 커밋한 패키지 하나를 열어 표의 줄 entry·새로 가져온 버전 fresh와 대조한다.
void EnginePackageCheck(const PlumeEngineScriptEntry& entry, ModuleBench& bench,
                        usize index) noexcept {
    EnginePackageEnv env(&bench.env.names);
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
    EnginePackageVersionsCurrent(env.types, state.Contents(), entry);

    // 가져오기 기록: 지금 임포터 이름·판, 원본 하나(Engine 루트 상대 경로 = 표), 그 크기·해시가
    // 지금 원본과 같음.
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
    REQUIRE(
        static_cast<bool>(InstantiatePackages(transaction, states, nullptr, packages, &failure)));
    RootRef<Object> roots[1];
    REQUIRE(static_cast<bool>(transaction.Commit(packages, roots)));
    auto representative = env.registry->FindChild(env.registry->OwnerAccess(), packages[0], "");
    REQUIRE(static_cast<bool>(representative));
    ObjectHandle versionHandle{};
    {
        auto script =
            env.registry->Resolve<PlumeScript>(env.registry->OwnerAccess(), representative.Value());
        REQUIRE(static_cast<bool>(script));
        auto value = script.Value().Get();
        REQUIRE(static_cast<bool>(value));
        const PlumeScript& fresh = bench.Script(index);
        CHECK(value.Value()->exposedVersion == entry.versionId);
        CHECK(value.Value()->exposedVersion == fresh.exposedVersion);
        CHECK(value.Value()->role == fresh.role);
        CHECK(value.Value()->versioningEnabled == fresh.versioningEnabled);
        // 엔진 라이브러리 스크립트는 즉시 상수를 두지 않는다(단계 스크립트 칸).
        CHECK(value.Value()->liveConstants.IsEmpty());
        CHECK(fresh.liveConstants.IsEmpty());
        REQUIRE(value.Value()->versions.Size() == 1);
        versionHandle = value.Value()->versions[0];
    }

    auto version =
        env.registry->Resolve<PlumeScriptVersion>(env.registry->OwnerAccess(), versionHandle);
    REQUIRE(static_cast<bool>(version));
    auto loaded = version.Value().Get();
    REQUIRE(static_cast<bool>(loaded));
    CHECK(loaded.Value()->version.id == entry.versionId);
    EnginePackageVersionSame(*loaded.Value(), *env.pool, *env.registry, bench.Version(index),
                             bench.env.names, bench.env.objects);
    String stored(env.allocator);
    String fresh(env.allocator);
    REQUIRE(
        EnginePackageGraphText(env.allocator, *env.pool, *env.registry, *loaded.Value(), stored));
    REQUIRE(EnginePackageGraphText(bench.env.allocator, bench.env.names, bench.env.objects,
                                   bench.Version(index), fresh));
    if (stored.View() != fresh.View()) {
        EnginePackagePrintDifference(entry.packagePath, stored.View(), fresh.View());
    }

    CHECK(stored.View() == fresh.View());
}

} // namespace

// Content/Plume 아래(하위 폴더 포함) 모든 패키지가 표의 패키지이고 표의 모든 패키지가 그 목록에
// 있다(표에 없는 엔진 Plume 패키지·지우지 않은 옛 패키지가 없다). 표는 100줄이다(PU8h3까지 — 앞
// 단계 60·메시 라이브러리 37(09.21.14절)·카메라 거리 3(09.23.5절)). 줄을 더하거나 빼면 이 수도 함께
// 고친다.
TEST(PlumeCook_EnginePackageList) {
    SystemAllocator allocator;
    Array<String> packages(allocator);
    REQUIRE(BenchListEngineFiles(EnginePackagePlumeFolder, EnginePackageExtension, allocator,
                                 packages));
    constexpr usize EnginePackageRows = 100;
    CHECK(sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]) == EnginePackageRows);
    CHECK(packages.Size() == EnginePackageRows);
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

// UE bSuggested가 참인 엔진 스크립트(Add Velocity 1.2, RGBToHSV·HSVToRGB 2.0, Shape Location
// 1.1, Scale Color 1.1, Spawn Rate 1.0, Spawn Burst Instantaneous 1.1, Transform
// Quaternion·Skeletal Mesh Location — 09.21.14절)만 suggested다(원본 버전 속성 —
// 06.12.16·06.12.17·06.12.19·06.12.21· 06.12.23절).
TEST(PlumeCook_EngineScriptsSuggested) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (usize index = 0; index < bench.Count(); ++index) {
        const AssetId id = PlumeEngineScripts[index].id;
        const bool expected =
            id == PlumeEngineScriptAddVelocityId || id == PlumeEngineScriptRGBToHSVId ||
            id == PlumeEngineScriptHSVToRGBId || id == PlumeEngineScriptShapeLocationId ||
            id == PlumeEngineScriptScaleColorId || id == PlumeEngineScriptSpawnRateId ||
            id == PlumeEngineScriptSpawnBurst_InstantaneousId ||
            id == PlumeEngineScriptTransformQuaternionId ||
            id == PlumeEngineScriptSkeletalMeshLocationId;
        CHECK(bench.Version(index).suggested == expected);
    }
}

// 라이브러리 목록에 보이는 범위는 UE 노출 판 값이다: Drag Velocity·Transform Stack Rotation·Find
// Skeletal Mesh Triangle Normal·Scale Attributes By Camera Distance는 Unexposed, Random Range
// Float·Integer와 메시 표본 모듈 일곱(Sample Static Mesh 둘, Static Mesh Velocity, Sample Skeletal
// Mesh Skeleton, Surface 둘)은 Hidden이고 나머지는 Library다(06.12.20 PU4f3b, 06.12.23절 PU4f5b,
// 09.21.14절·09.23.5절 — UE 메타데이터에서 읽는다).
TEST(PlumeCook_EngineScriptsVisibility) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (usize index = 0; index < bench.Count(); ++index) {
        const AssetId id = PlumeEngineScripts[index].id;
        PlumeLibraryVisibility expected = PlumeLibraryVisibility::Library;
        if (id == PlumeEngineScriptDragVelocityId ||
            id == PlumeEngineScriptTransformStack_RotationId ||
            id == PlumeEngineScriptFindSkeletalMeshTriangleNormalId ||
            id == PlumeEngineScriptScaleAttributesByCameraDistanceId) {
            expected = PlumeLibraryVisibility::Unexposed;
        } else if (id == PlumeEngineScriptRandomRangeFloatId ||
                   id == PlumeEngineScriptRandomRangeIntegerId ||
                   id == PlumeEngineScriptSampleStaticMeshId ||
                   id == PlumeEngineScriptSampleStaticMesh_PositionOnlyId ||
                   id == PlumeEngineScriptStaticMeshVelocityId ||
                   id == PlumeEngineScriptSampleSkeletalMeshSkeletonId ||
                   id == PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedId ||
                   id == PlumeEngineScriptSampleSkeletalMeshSurfaceId) {
            expected = PlumeLibraryVisibility::Hidden;
        }

        CHECK(bench.Version(index).libraryVisibility == expected);
    }
}

// 폐기 판은 Sample Static Mesh Position Only(추천 Sample Static Mesh)와 옛 Sample Skeletal Mesh
// Surface(추천 Surface 아래 새 판)뿐이고 이유 글은 없다(UE DeprecationMessage가 빔). 폐기가 아니면
// 추천도 없다. 실험 표지는 없다(09.21.14절 PUD392).
TEST(PlumeCook_EngineScriptsDeprecated) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (usize index = 0; index < bench.Count(); ++index) {
        const AssetId id = PlumeEngineScripts[index].id;
        const PlumeScriptVersion& version = bench.Version(index);
        AssetId recommendation{};
        if (id == PlumeEngineScriptSampleStaticMesh_PositionOnlyId) {
            recommendation = PlumeEngineScriptSampleStaticMeshId;
        } else if (id == PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedId) {
            recommendation = PlumeEngineScriptSampleSkeletalMeshSurfaceId;
        }

        CHECK(version.deprecated == !recommendation.IsNull());
        CHECK(version.deprecationRecommendation.asset == recommendation);
        CHECK(version.deprecationRecommendation.objectPath.IsEmpty());
        CHECK(version.deprecationNote.IsEmpty());
        CHECK(!version.experimental);
        CHECK(version.experimentalNote.IsEmpty());
    }
}

// 쓰임 안내 글(UE NoteMessage)은 Export Particle Data To Blueprint·SubUV Animation과 Skeletal Mesh
// 따라가기 모듈 셋(Initialize·Prepare·Traverse)·Distance To Camera에만 있다(09.21.14절 PUD392·
// 09.23.5절).
TEST(PlumeCook_EngineScriptsUsageNote) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (usize index = 0; index < bench.Count(); ++index) {
        const AssetId id = PlumeEngineScripts[index].id;
        const bool expected = id == PlumeEngineScriptExportParticleDataToBlueprintId ||
                              id == PlumeEngineScriptSubUVAnimationId ||
                              id == PlumeEngineScriptInitializeTraverseSkeletalMeshId ||
                              id == PlumeEngineScriptPrepareTraverseSkeletalMeshId ||
                              id == PlumeEngineScriptTraverseSkeletalMeshId ||
                              id == PlumeEngineScriptDistanceToCameraId;
        CHECK(bench.Version(index).usageNote.IsEmpty() == !expected);
    }
}

// 패키지 대조가 비교하는 칸 수가 지금 스키마 자기 필드 수와 같다(칸을 더하면 비교도 더하게 —
// 패키지와 무관해 한 번만 돈다).
TEST(PlumeCook_EnginePackageFieldsCovered) {
    EnginePackageEnv env;
    REQUIRE(env.Ready());
    EnginePackageFieldsCovered(env.types);
}

// 패키지 경로가 /Engine/ mount 밖이면 저장소 파일 경로를 만들지 않는다.
TEST(PlumeCook_EnginePackageFileRejectsOtherMount) {
    SystemAllocator allocator;
    String file(allocator);
    CHECK(!EnginePackageFile("/Game/Plume/Modules/Update/Forces/GravityForce", file));
    CHECK(EnginePackageFile(BenchEntry(PlumeEngineScriptGravityForceId).packagePath, file));
    CHECK(file.View() == "Content/Plume/Modules/Update/Forces/GravityForce.rasset");
}

} // namespace rocks::plume_cook_test
