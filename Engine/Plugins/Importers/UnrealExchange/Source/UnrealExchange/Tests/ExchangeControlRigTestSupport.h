#pragma once

#include "../../../../../../Source/Runtime/ControlRig/Tests/RigTestHierarchy.h"
#include "ExchangeMeshTestSupport.h"
#include "ExchangeRigLibraries.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModule.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <UnrealExchange/ExchangeControlRig.h>

// 교환 Control Rig 변환의 시험이 함께 쓰는 환경이다(Docs/Design/UnrealExchange 28.14절).
namespace rocks::exchange_test {

inline constexpr AssetId ControlRigMeshId{Guid{0x4b, 0x11}};
inline constexpr AssetId ControlRigSkeletonId{Guid{0x4b, 0x12}};
// 시험하는 rig의 UE 경로다.
inline constexpr StringView RigObjectPath = "/Game/A/Rig.Rig";
inline constexpr StringView ControlRigMeshPath = "/Game/A/Mesh.Mesh";
inline constexpr StringView ControlRigSkeletonPath = "/Game/A/Skeleton.Skeleton";

// 빈 ControlRig 에셋 하나가 있는 Registry다.
struct ControlRigImportScene : rig_test::RigScene {
    ControlRigImportScene() noexcept : env(&names) {
        ready =
            env.Ready() && RegisterControlRigTypes(env.modules).IsOk() && Create(0x4352, root, rig);
    }

    // 빈 ControlRig 에셋을 새로 만든다. asset은 madeRoot가 살아 있는 동안 산다.
    bool Create(uint64 packageId, RootRef<Object>& madeRoot, ObjectHandle& asset) noexcept {
        ConstructionContext transaction(Registry(), Access());
        auto package = NewPackage(transaction, asset_test::FixedId(packageId), PackageKind::Editor);
        if (!package) {
            return false;
        }

        auto made =
            NewRepresentativeAsset(transaction, package.Value(), GeneratedType<ControlRig>::Id());
        auto committed = made ? transaction.Commit()
                              : Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
        if (!committed) {
            return false;
        }

        madeRoot = Move(committed.Value());
        asset = made.Value();
        return true;
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    ObjectAccessContext Access() noexcept {
        return Registry().OwnerAccess();
    }

    ControlRig& Rig() noexcept {
        return *asset_test::Pointer<ControlRig>(Registry(), rig);
    }

    asset_test::AssetEnv env;
    RootRef<Object> root;
    ObjectHandle rig;
    bool ready = false;
};

// 변환할 문서의 조각이다. 적지 않은 것은 비어 있다.
struct ControlRigText {
    StringView elements = "[]";
    StringView variables = "[]";
    StringView types = "[]";
    StringView rigType = "IndependentRig";
    StringView settings = "{}";
    StringView graphs = "[]";
    StringView modules = "[]";
    StringView connections = "[]";
    StringView objectPath = RigObjectPath;
};

// 문서 하나를 변환한 결과다.
//
//   ControlRigAttempt attempt(scene, {.elements = R"([{"type": "Bone", "name": "root"}])"});
//   REQUIRE(attempt.Clean());
struct ControlRigAttempt {
    ControlRigAttempt(ControlRigImportScene& scene, const ControlRigText& text,
                      Span<const JsonEdit> edits = {},
                      const ControlRigDocumentNodeRegistry* documentNodes = nullptr,
                      const RigLibraries* libraries = nullptr) noexcept
        : source(scene.allocator), document(scene.allocator), asset(scene.allocator),
          references(scene.allocator), rig(scene.allocator) {
        StringBuilder<> made(scene.allocator);
        StringBuilder<> edited(scene.allocator);
        ready = scene.ready &&
                made.TryAppendFormat(
                        R"({{"settings": {}, "data": {{"rigType": "{}", "elements": {}, )"
                        R"("variables": {}, "graphs": {}, "modules": {}, "connections": {}, )"
                        R"("types": {}}}}})",
                        text.settings, text.rigType, text.elements, text.variables, text.graphs,
                        text.modules, text.connections, text.types)
                    .IsOk() &&
                source.Parse(made.View()).Succeeded() &&
                ToText(source.Root(), edits, scene.allocator, edited) &&
                document.Parse(edited.View()).Succeeded() &&
                AddReference(scene, ControlRigMeshPath, ControlRigMeshId) &&
                AddReference(scene, ControlRigSkeletonPath, ControlRigSkeletonId);
        if (!ready) {
            return;
        }

        for (usize index = 0; libraries != nullptr && index < libraries->Items().Size(); ++index) {
            const RigLibraries::Item& item = libraries->Items()[index];
            ready = ready && AddReference(scene, item.path.View(), AssetId{item.id});
        }

        asset.objectPath = text.objectPath;
        asset.exchangeClass = ExchangeClass::ControlRig;
        asset.state = ExchangeAssetState::Ready;
        asset.settings = document.Root().Find("settings");
        asset.data = document.Root().Find("data");
        input = {&asset,    &references, &scene.Registry(), scene.Access(), documentNodes,
                 libraries, {}};
        error = rig.Build(input, failure).Error();
    }

    bool AddReference(ControlRigImportScene& scene, StringView path, AssetId id) noexcept {
        String key(scene.allocator);
        return key.TryAssign(path).IsOk() && references.Insert(Move(key), id).IsOk();
    }

    bool Built() const noexcept {
        return ready && error == ErrorCode::None;
    }

    bool Clean() const noexcept {
        return Built() && rig.Warnings().IsEmpty();
    }

    // 경고가 이것 하나뿐이다.
    bool Warned(StringView key, ExchangeControlRigRow row,
                AssetDiagnosticCode code = AssetDiagnosticCode::UnsupportedSetting) const noexcept {
        return Built() && rig.Warnings().Size() == 1 && Has(key, row, code);
    }

    bool Has(StringView key, ExchangeControlRigRow row,
             AssetDiagnosticCode code = AssetDiagnosticCode::UnsupportedSetting) const noexcept {
        for (const ExchangeSettingWarning& warning : rig.Warnings()) {
            if (warning.key == key && warning.code == code &&
                warning.detail == static_cast<uint64>(row)) {
                return true;
            }
        }

        return false;
    }

    bool Rejected(ExchangeControlRigRow row) const noexcept {
        return ready && error == ErrorCode::CorruptData &&
               failure.code == AssetDiagnosticCode::CorruptBundle &&
               failure.detail == static_cast<uint64>(row);
    }

    // 이름과 종류가 맞는 요소다. 없으면 null이다.
    const ControlRigElement* Element(RigElementKind kind, Name name) const noexcept {
        for (const ControlRigElement& element : rig.Elements()) {
            if (element.kind == kind && element.name == name) {
                return &element;
            }
        }

        return nullptr;
    }

    const ControlRigVariable* Variable(Name name) const noexcept {
        for (const ControlRigVariable& variable : rig.Variables()) {
            if (variable.name == name) {
                return &variable;
            }
        }

        return nullptr;
    }

    JsonDocument source;
    JsonDocument document;
    ExchangeAsset asset;
    OrderedMap<String, AssetId> references;
    ExchangeControlRigInput input;
    ExchangeControlRig rig;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool ready = false;
};

// 수의 목록이 같은지다. 예: HasNumbers(value.numbers.View(), 1.0, 2.0)
template <typename... Numbers>
bool HasNumbers(Span<const double> read, Numbers... expected) noexcept {
    const double numbers[] = {0.0, static_cast<double>(expected)...};
    if (read.Size() != sizeof...(expected)) {
        return false;
    }

    for (usize index = 0; index < read.Size(); ++index) {
        if (math::Abs(read[index] - numbers[index + 1]) > 1.0e-9) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::exchange_test
