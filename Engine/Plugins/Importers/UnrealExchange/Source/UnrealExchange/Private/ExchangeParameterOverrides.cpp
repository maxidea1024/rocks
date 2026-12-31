#include "ExchangeParameterOverrides.h"

#include "ExchangeJsonRead.h"
#include "ExchangeSettingValues.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <NodeGraph/NodePropertyReader.h>

// 인스턴스 override 변환이다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3b1 3–5).

namespace rocks::exchange_detail {

namespace {

// 함수 호출 노드 타입과 그 참조 칸이다(MaterialSystem 19.13절).
constexpr StringView FunctionCallType = "Material.FunctionCall";
constexpr StringView MaterialFunctionField = "materialFunction";
constexpr StringView AssetIdField = "assetId";
constexpr StringView SharedField = "shared";
// 함수 호출 깊이 상한이다(MaterialCompiler MaxFunctionCallDepth — 번역도 넘으면 V9 오류다).
constexpr uint32 MaxCallDepth = 64;
// 함수 그래프 노드 순회 범위다(기본값 모으기는 호출 먼저, 다음 파라미터 — UX4b1b3b2 2).
enum NodeFilter : uint8 {
    AllNodes,
    CallNodes,
    ParameterNodes
};

constexpr NodeFilter DefaultsPasses[] = {CallNodes, ParameterNodes};
// 함수 인스턴스 부모 사슬 상한이다(머티리얼 인스턴스 사슬과 같은 상한 — 순환 방지).
constexpr usize MaxParentChain = MaxMaterialInstanceChain;

// UE override 값 모양이다. ObjectReference는 Rocks ObjectRef 값(에셋 경로 — 텍스처·SVT·가상 텍스처,
// 쿠킹 Hard 간선), AssetReference는 MaterialAssetReference 값(AssetId)이다.
enum class ValueShape : uint8 {
    Scalar,
    Color,
    Double4,
    ObjectReference,
    AssetReference,
    Font,
    Switch,
    Mask
};

// UE override 배열 하나와 Rocks 필드다(UX4b1b3b1 5).
struct OverrideArray {
    StringView ueKey;
    StringView rocksKey;
    material::MaterialParameterType type;
    ValueShape shape;
    // static이면 bOverride 참인 원소만 쓴다(UE IsOverride).
    bool isStatic;
};

constexpr OverrideArray OverrideArrays[] = {
    {"ScalarParameterValues", "scalarOverrides", material::MaterialParameterType::Scalar,
     ValueShape::Scalar, false},
    {"VectorParameterValues", "vectorOverrides", material::MaterialParameterType::Vector,
     ValueShape::Color, false},
    {"DoubleVectorParameterValues", "doubleVectorOverrides",
     material::MaterialParameterType::DoubleVector, ValueShape::Double4, false},
    {"TextureParameterValues", "textureOverrides", material::MaterialParameterType::Texture,
     ValueShape::ObjectReference, false},
    {"TextureCollectionParameterValues", "textureCollectionOverrides",
     material::MaterialParameterType::TextureCollection, ValueShape::AssetReference, false},
    {"ParameterCollectionParameterValues", "collectionOverrides",
     material::MaterialParameterType::ParameterCollection, ValueShape::AssetReference, false},
    {"RuntimeVirtualTextureParameterValues", "virtualTextureOverrides",
     material::MaterialParameterType::RuntimeVirtualTexture, ValueShape::ObjectReference, false},
    {"SparseVolumeTextureParameterValues", "sparseVolumeTextureOverrides",
     material::MaterialParameterType::SparseVolumeTexture, ValueShape::ObjectReference, false},
    {"FontParameterValues", "fontOverrides", material::MaterialParameterType::Font,
     ValueShape::Font, false},
    {"StaticSwitchParameterValues", "staticSwitchOverrides",
     material::MaterialParameterType::StaticSwitch, ValueShape::Switch, true},
    {"StaticComponentMaskParameterValues", "staticComponentMaskOverrides",
     material::MaterialParameterType::StaticComponentMask, ValueShape::Mask, true},
};

// UE FMaterialParameterInfo 칸과 값이다.
constexpr StringView ParameterInfoKey = "ParameterInfo";
constexpr StringView InfoNameKey = "Name";
constexpr StringView InfoAssociationKey = "Association";
constexpr StringView InfoIndexKey = "Index";
constexpr StringView GlobalAssociation = "GlobalParameter";
constexpr int64 NoParameterIndex = -1;
constexpr StringView ParameterValueKey = "ParameterValue";
constexpr StringView OverrideKey = "bOverride";
constexpr StringView SwitchValueKey = "Value";
constexpr StringView FontValueKey = "FontValue";
constexpr StringView FontPageKey = "FontPage";
constexpr StringView ReferencePathKey = "objectPath";
constexpr StringView ColorKeys[] = {"R", "G", "B", "A"};
constexpr StringView RocksColorKeys[] = {"r", "g", "b", "a"};
constexpr StringView VectorKeys[] = {"X", "Y", "Z", "W"};
constexpr StringView RocksVectorKeys[] = {"x", "y", "z", "w"};
constexpr usize ValueComponents = 4;
// 원소 공용 칸(쓰지 않는 UE 칸 포함)과 scalar atlas 칸이다(UE FScalarParameterValue::AtlasData).
constexpr StringView CommonElementKeys[] = {"ParameterInfo", "ExpressionGUID",
                                            "ParameterName_DEPRECATED"};
constexpr StringView AtlasDataKey = "AtlasData";
constexpr StringView AtlasPositionKey = "bIsUsedAsAtlasPosition";
constexpr StringView ValueMembers[] = {"ParameterValue"};
constexpr StringView FontMembers[] = {"FontValue", "FontPage"};
constexpr StringView SwitchMembers[] = {"bOverride", "Value"};
constexpr StringView MaskMembers[] = {"bOverride", "R", "G", "B", "A"};
// JSON 출력 키다(Rocks override struct 필드).
constexpr StringView KeyField = "key";
constexpr StringView OwnerField = "ownerAssetId";
constexpr StringView ParameterIdField = "parameterId";
constexpr StringView ScopeField = "scope";
constexpr StringView KindField = "kind";
constexpr StringView CallPathField = "callPath";
constexpr StringView GlobalScope = "Global";
constexpr StringView FunctionCallScope = "FunctionCall";
constexpr StringView ValueField = "value";
constexpr StringView FontField = "font";
constexpr StringView PageField = "page";
// Guid 텍스트 버퍼 크기다.
constexpr usize GuidTextBytes = 64;

bool SameIgnoreCase(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < left.ByteCount(); ++index) {
        char a = left.Data()[index];
        char b = right.Data()[index];
        a = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
        b = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
        if (a != b) {
            return false;
        }
    }

    return true;
}

bool SamePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 자리 모으기 상태다.
struct SiteCollector {
    AssetImportContext& context;
    const material::MaterialNodeCatalog& catalog;
    Array<ParameterSite>& out;
    Array<ExchangeSettingWarning>& warnings;
    Name callType;
    // 지금 도는 호출 사슬의 함수 객체다(순환 검사).
    Array<ObjectHandle> stack;
    // 기본값 모으기(UX4b1b3b2 2)면 공유 파라미터 기본값을 더한다.
    Array<ExchangeFunctionParameter>* defaults = nullptr;
    usize defaultsCall = 0;
    // 머티리얼 인스턴스 키면 owner가 다른 자리를 구분한다(쿠킹 표 키 — UX4b2 3).
    bool distinctOwners = false;

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept {
        ExchangeSettingWarning warning;
        warning.code = code;
        warning.detail = detail;
        return warnings.TryPushBack(warning);
    }

    // 함수 인스턴스면 부모 사슬 끝의 MaterialFunction이다(아니면 NotFound·TypeMismatch).
    Result<ObjectHandle> BaseFunction(ObjectHandle function) noexcept {
        ObjectRegistry& registry = context.Registry();
        ObjectHandle current = function;
        for (usize step = 0; step <= MaxParentChain; ++step) {
            if (current == ObjectHandle{}) {
                return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
            }

            auto type = registry.AcquireType(context.Access(), current);
            if (!type) {
                return Result<ObjectHandle>::Failure(type.Error());
            }

            if (type.Value().IsA(TypeIdOf<MaterialFunction>())) {
                return Result<ObjectHandle>::Success(current);
            }

            if (!type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
                return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
            }

            auto lease = registry.Resolve<MaterialFunctionInstance>(context.Access(), current);
            if (!lease) {
                return Result<ObjectHandle>::Failure(lease.Error());
            }

            auto pointer = lease.Value().Get();
            if (!pointer) {
                return Result<ObjectHandle>::Failure(pointer.Error());
            }

            current = pointer.Value()->parent.Handle();
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<void> AddDefault(const material::MaterialParameterMetadata& metadata) noexcept {
        ExchangeFunctionParameter parameter(defaults->GetAllocator());
        parameter.callNode = defaultsCall;
        parameter.type = metadata.type;
        parameter.asset = AssetId{metadata.texture};
        for (usize at = 0; at < material::MaterialParameterComponents; ++at) {
            parameter.defaults[at] = metadata.defaults[at];
        }

        if (auto assigned = parameter.name.TryAssign(metadata.name); !assigned) {
            return assigned;
        }

        return defaults->TryPushBack(Move(parameter));
    }

    Result<void> AddSite(material::MaterialParameterType type, StringView name, Guid parameterId,
                         AssetId owner, Span<const Guid> callPath) noexcept {
        for (const ParameterSite& site : out) {
            if (site.type == type && site.parameterId == parameterId &&
                SamePath(site.callPath.View(), callPath) &&
                (!distinctOwners || site.owner == owner)) {
                return Result<void>::Success();
            }
        }

        ParameterSite site(out.GetAllocator());
        site.type = type;
        site.parameterId = parameterId;
        site.owner = owner;
        if (auto assigned = site.name.TryAssign(name); !assigned) {
            return assigned;
        }

        if (auto copied = site.callPath.TryAppend(callPath); !copied) {
            return copied;
        }

        return out.TryPushBack(Move(site));
    }

    // function(MaterialFunction) 그래프의 파라미터 자리를 모으고 호출을 따라 들어간다.
    // function(MaterialFunction) 그래프를 owner(자리의 ownerAssetId) 아래에서 돈다.
    Result<void> Visit(ObjectHandle function, AssetId owner, Array<Guid>& path) noexcept {
        ObjectRegistry& registry = context.Registry();
        if (path.Size() >= MaxCallDepth) {
            return Warn(AssetDiagnosticCode::UnsupportedSetting, path.Size());
        }

        for (const ObjectHandle& open : stack) {
            if (open == function) {
                return Warn(AssetDiagnosticCode::UnsupportedSetting, path.Size());
            }
        }

        auto lease = registry.Resolve<MaterialFunction>(context.Access(), function);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto pointer = lease.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        return VisitDocument(function, pointer.Value()->graph, owner, path);
    }

    // self(함수·머티리얼)의 그래프 document를 돈다.
    Result<void> VisitDocument(ObjectHandle self, const nodegraph::GraphDocument& document,
                               AssetId owner, Array<Guid>& path) noexcept {
        if (auto pushed = stack.TryPushBack(self); !pushed) {
            return pushed;
        }

        // 기본값 모으기면 호출된 함수 먼저, 다음 이 함수의 파라미터다(UE 순회 —
        // MaterialCachedData.cpp:430-458). 자리 모으기는 노드 순서 한 번이다(출력 순서가 그대로다).
        if (defaults == nullptr) {
            if (auto visited = VisitNodes(document, owner, path, AllNodes); !visited) {
                return visited;
            }
        } else {
            for (const NodeFilter filter : DefaultsPasses) {
                if (auto visited = VisitNodes(document, owner, path, filter); !visited) {
                    return visited;
                }
            }
        }

        (void)stack.TryPopBack();
        return Result<void>::Success();
    }

    // document 노드 가운데 filter에 맞는 것을 처리한다.
    Result<void> VisitNodes(const nodegraph::GraphDocument& document, AssetId owner,
                            Array<Guid>& path, NodeFilter filter) noexcept {
        Allocator& allocator = out.GetAllocator();
        for (const nodegraph::Graph& graph : document.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const bool call = node.type == callType;
                if ((filter == CallNodes && !call) || (filter == ParameterNodes && call)) {
                    continue;
                }

                const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
                if (definition == nullptr || definition->propertiesSchema == nullptr) {
                    continue;
                }

                auto reader = nodegraph::NodePropertyReader::Open(
                    allocator, node.properties.bytes.View(), definition->propertiesSchema());
                if (!reader) {
                    if (reader.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(reader.Error());
                    }

                    // 읽지 못하는 노드는 번역이 진단한다.
                    continue;
                }

                if (node.type == callType) {
                    if (auto called = VisitCall(reader.Value(), node.id, path); !called) {
                        return called;
                    }

                    continue;
                }

                if (definition->parameterValue == nullptr) {
                    continue;
                }

                material::MaterialParameterMetadata metadata;
                auto read = definition->parameterValue(reader.Value(), metadata);
                if (!read) {
                    if (read.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(read.Error());
                    }

                    continue;
                }

                if (!read.Value()) {
                    continue;
                }

                auto shared = reader.Value().ReadBool(SharedField, false);
                if (!shared) {
                    if (shared.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(shared.Error());
                    }

                    continue;
                }

                if (defaults != nullptr && shared.Value()) {
                    if (auto added = AddDefault(metadata); !added) {
                        return added;
                    }
                }

                const Span<const Guid> sitePath = shared.Value() ? Span<const Guid>() : path.View();
                if (auto added = AddSite(metadata.type, metadata.name, metadata.parameterId, owner,
                                         sitePath);
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> VisitCall(nodegraph::NodePropertyReader& reader, Guid callNode,
                           Array<Guid>& path) noexcept {
        auto reference = reader.OpenStruct(
            MaterialFunctionField, GeneratedType<material::MaterialAssetReference>::Schema());
        if (!reference) {
            return reference.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(reference.Error())
                       : Result<void>::Success();
        }

        auto id = reference.Value().ReadGuid(AssetIdField, Guid{});
        if (!id) {
            return id.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(id.Error())
                                                        : Result<void>::Success();
        }

        if (id.Value() == Guid{}) {
            return Result<void>::Success();
        }

        // 열지 못하는 호출 대상은 그 함수 임포트·번역이 진단한다.
        auto opened = context.OpenAsset(AssetId{id.Value()});
        if (!opened) {
            return opened.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(opened.Error())
                                                            : Result<void>::Success();
        }

        auto base = BaseFunction(opened.Value());
        if (!base) {
            return base.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(base.Error())
                                                          : Result<void>::Success();
        }

        // owner는 호출이 가리킨 에셋이다(함수 인스턴스면 그 인스턴스 — MaterialSystem 9.2절).
        auto owner = OutermostPackageId(context.Registry(), context.Access(), opened.Value());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (auto pushed = path.TryPushBack(callNode); !pushed) {
            return pushed;
        }

        auto visited = Visit(base.Value(), owner.Value(), path);
        (void)path.TryPopBack();
        return visited;
    }
};

// 값 모양의 값 칸이다.
Span<const StringView> ShapeMembers(ValueShape shape) noexcept {
    switch (shape) {
    case ValueShape::Font:
        return Span<const StringView>(FontMembers);
    case ValueShape::Switch:
        return Span<const StringView>(SwitchMembers);
    case ValueShape::Mask:
        return Span<const StringView>(MaskMembers);
    default:
        return Span<const StringView>(ValueMembers);
    }
}

// 원소 하나를 쓰는 상태다.
struct OverrideWriter {
    JsonWriter& writer;
    const OrderedMap<String, AssetId>& references;
    Array<ExchangeSettingWarning>& warnings;
    Allocator& allocator;

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail, StringView key) noexcept {
        ExchangeSettingWarning warning;
        warning.code = code;
        warning.detail = detail;
        warning.key = key;
        return warnings.TryPushBack(warning);
    }

    // 원소의 모르는 멤버는 UnsupportedSetting이다. AtlasData는 atlas 위치로 쓸 때만(Rocks
    // override에 curve·atlas 칸이 없다) 경고한다(UX4b1b3b1 3).
    Result<void> CheckMembers(const OverrideArray& array, JsonValue item, uint64 detail,
                              StringView name) noexcept {
        for (usize at = 0; at < item.Size(); ++at) {
            const StringView key = item.KeyAt(at);
            bool known = false;
            for (const StringView& common : CommonElementKeys) {
                known = known || common == key;
            }

            for (const StringView& member : ShapeMembers(array.shape)) {
                known = known || member == key;
            }

            if (array.shape == ValueShape::Scalar && key == AtlasDataKey) {
                const JsonValue used = exchange_detail::Member(item.ValueAt(at), AtlasPositionKey);
                known = !(used.IsBool() && used.GetBool());
            }

            if (!known) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, detail, name);
                    !warned) {
                    return warned;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteGuid(Guid value) noexcept {
        StringBuilder<GuidTextBytes> text(allocator);
        if (auto formatted = text.TryAppendFormat("{}", value); !formatted) {
            return formatted;
        }

        return writer.String(text.View());
    }

    Result<void> WriteKey(const ParameterSite& site) noexcept {
        const bool global = site.callPath.IsEmpty();
        const bool written =
            writer.Key(KeyField) && writer.BeginObject() && writer.Key(OwnerField) &&
            WriteGuid(site.owner.value) && writer.Key(ParameterIdField) &&
            WriteGuid(site.parameterId) && writer.Key(ScopeField) && writer.BeginObject() &&
            writer.Key(KindField) && writer.String(global ? GlobalScope : FunctionCallScope) &&
            writer.Key(CallPathField) && writer.BeginArray();
        if (!written) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const Guid& call : site.callPath) {
            if (auto guid = WriteGuid(call); !guid) {
                return guid;
            }
        }

        return writer.EndArray() && writer.EndObject() && writer.EndObject()
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 원소 값 칸을 쓴다(키 뒤 — 같은 객체 안).
    Result<void> WriteValue(const OverrideArray& array, JsonValue item, StringView assetPath,
                            const AssetId* asset) noexcept {
        const JsonValue value = exchange_detail::Member(item, ParameterValueKey);
        switch (array.shape) {
        case ValueShape::Scalar:
            return writer.Key(ValueField) && writer.Value(value)
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::OutOfMemory);
        case ValueShape::Color:
            if (!writer.Key(ValueField) || !writer.BeginObject()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (usize at = 0; at < ValueComponents; ++at) {
                if (!writer.Key(RocksColorKeys[at]) ||
                    !writer.Value(exchange_detail::Member(value, ColorKeys[at]))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            return writer.EndObject() ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::OutOfMemory);
        case ValueShape::Double4:
            for (usize at = 0; at < ValueComponents; ++at) {
                if (!writer.Key(RocksVectorKeys[at]) ||
                    !writer.Value(exchange_detail::Member(value, VectorKeys[at]))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            return Result<void>::Success();
        case ValueShape::ObjectReference:
            return writer.Key(ValueField) && writer.String(assetPath)
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::OutOfMemory);
        case ValueShape::AssetReference:
        case ValueShape::Font: {
            const bool font = array.shape == ValueShape::Font;
            if (!writer.Key(font ? FontField : ValueField) || !writer.BeginObject() ||
                !writer.Key(AssetIdField) || !WriteGuid(asset->value) || !writer.EndObject()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (font && (!writer.Key(PageField) ||
                         !writer.Value(exchange_detail::Member(item, FontPageKey)))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }

        case ValueShape::Switch:
            return writer.Key(ValueField) &&
                           writer.Value(exchange_detail::Member(item, SwitchValueKey))
                       ? Result<void>::Success()
                       : Result<void>::Failure(ErrorCode::OutOfMemory);
        case ValueShape::Mask:
            for (usize at = 0; at < ValueComponents; ++at) {
                if (!writer.Key(RocksColorKeys[at]) ||
                    !writer.Value(exchange_detail::Member(item, ColorKeys[at]))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            return Result<void>::Success();
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

// 원소 값 모양이 맞는가(에셋 값은 null 또는 objectPath 객체).
bool ValidValue(const OverrideArray& array, JsonValue item) noexcept {
    const JsonValue value = exchange_detail::Member(item, ParameterValueKey);
    const auto numbers = [](JsonValue object, const StringView(&keys)[ValueComponents]) noexcept {
        for (const StringView& key : keys) {
            if (!exchange_detail::Member(object, key).IsNumber()) {
                return false;
            }
        }

        return true;
    };

    const auto reference = [](JsonValue object) noexcept {
        return object.IsNull() || exchange_detail::Member(object, ReferencePathKey).IsString();
    };

    switch (array.shape) {
    case ValueShape::Scalar:
        return value.IsNumber();
    case ValueShape::Color:
        return numbers(value, ColorKeys);
    case ValueShape::Double4:
        return numbers(value, VectorKeys);
    case ValueShape::ObjectReference:
    case ValueShape::AssetReference:
        return reference(value);
    case ValueShape::Font:
        return reference(exchange_detail::Member(item, FontValueKey)) &&
               exchange_detail::Member(item, FontPageKey).IsNumber();
    case ValueShape::Switch:
        return exchange_detail::Member(item, SwitchValueKey).IsBool();
    case ValueShape::Mask:
        for (const StringView& key : ColorKeys) {
            if (!exchange_detail::Member(item, key).IsBool()) {
                return false;
            }
        }

        return true;
    }

    return false;
}

} // namespace

Result<void> CollectFunctionParameterSites(AssetImportContext& context,
                                           const material::MaterialNodeCatalog& catalog,
                                           ObjectHandle function, Array<ParameterSite>& out,
                                           Array<ExchangeSettingWarning>& warnings,
                                           bool& parentMissing) noexcept {
    parentMissing = false;
    NamePool* names = context.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto callType = names->TryIntern(FunctionCallType);
    if (!callType) {
        return Result<void>::Failure(callType.Error());
    }

    SiteCollector collector{context,  catalog,          out,
                            warnings, callType.Value(), Array<ObjectHandle>(out.GetAllocator())};
    auto base = collector.BaseFunction(function);
    if (!base) {
        parentMissing = base.Error() != ErrorCode::OutOfMemory;
        return Result<void>::Failure(base.Error());
    }

    auto owner = OutermostPackageId(context.Registry(), context.Access(), function);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Array<Guid> path(out.GetAllocator());
    return collector.Visit(base.Value(), owner.Value(), path);
}

Result<void> CollectMaterialParameterSites(AssetImportContext& context,
                                           const material::MaterialNodeCatalog& catalog,
                                           ObjectHandle material, Array<ParameterSite>& out,
                                           Array<ExchangeSettingWarning>& warnings,
                                           bool& parentMissing) noexcept {
    parentMissing = false;
    ObjectRegistry& registry = context.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto callType = names->TryIntern(FunctionCallType);
    if (!callType) {
        return Result<void>::Failure(callType.Error());
    }

    // 인스턴스 사슬 끝 Material이다(UX4b2 2).
    ObjectHandle current = material;
    for (usize step = 0;; ++step) {
        if (step > MaxParentChain || current == ObjectHandle{}) {
            parentMissing = true;
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto type = registry.AcquireType(context.Access(), current);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().IsA(TypeIdOf<Material>())) {
            break;
        }

        if (!type.Value().IsA(TypeIdOf<MaterialInstance>())) {
            parentMissing = true;
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto lease = registry.Resolve<MaterialInstance>(context.Access(), current);
        if (!lease) {
            parentMissing = lease.Error() != ErrorCode::OutOfMemory;
            return Result<void>::Failure(lease.Error());
        }

        auto pointer = lease.Value().Get();
        if (!pointer) {
            parentMissing = pointer.Error() != ErrorCode::OutOfMemory;
            return Result<void>::Failure(pointer.Error());
        }

        current = pointer.Value()->parent.Handle();
    }

    auto owner = OutermostPackageId(registry, context.Access(), current);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto lease = registry.Resolve<Material>(context.Access(), current);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto pointer = lease.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    SiteCollector collector{context,  catalog,          out,
                            warnings, callType.Value(), Array<ObjectHandle>(out.GetAllocator())};
    collector.distinctOwners = true;
    Array<Guid> path(out.GetAllocator());
    return collector.VisitDocument(current, pointer.Value()->graph, owner.Value(), path);
}

Result<void> CollectFunctionDefaults(AssetImportContext& context,
                                     const material::MaterialNodeCatalog& catalog,
                                     ObjectHandle function, usize callNode,
                                     Array<ExchangeFunctionParameter>& out,
                                     Array<ExchangeSettingWarning>& warnings) noexcept {
    NamePool* names = context.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto callType = names->TryIntern(FunctionCallType);
    if (!callType) {
        return Result<void>::Failure(callType.Error());
    }

    Array<ParameterSite> sites(out.GetAllocator());
    SiteCollector collector{context,  catalog,          sites,
                            warnings, callType.Value(), Array<ObjectHandle>(out.GetAllocator())};
    collector.defaults = &out;
    collector.defaultsCall = callNode;
    auto base = collector.BaseFunction(function);
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    auto owner = OutermostPackageId(context.Registry(), context.Access(), function);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Array<Guid> path(out.GetAllocator());
    return collector.Visit(base.Value(), owner.Value(), path);
}

Result<void> WriteParameterOverrides(JsonValue settings, Span<const ParameterSite> sites,
                                     const OrderedMap<String, AssetId>& references,
                                     JsonWriter& writer, Array<ExchangeSettingWarning>& warnings,
                                     uint64& corruptDetail, JsonValue staticSwitches,
                                     JsonValue staticMasks) noexcept {
    Allocator& allocator = warnings.GetAllocator();
    OverrideWriter out{writer, references, warnings, allocator};
    for (usize arrayIndex = 0; arrayIndex < sizeof(OverrideArrays) / sizeof(OverrideArrays[0]);
         ++arrayIndex) {
        const OverrideArray& array = OverrideArrays[arrayIndex];
        // static은 원소 위치가 따로 주어지면 그것이다(머티리얼 인스턴스 — UX4b2 3).
        JsonValue items = exchange_detail::Member(settings, array.ueKey);
        if (array.shape == ValueShape::Switch && staticSwitches.IsValid()) {
            items = staticSwitches;
        } else if (array.shape == ValueShape::Mask && staticMasks.IsValid()) {
            items = staticMasks;
        }

        if (!writer.Key(array.rocksKey) || !writer.BeginArray()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<StringView> used(allocator);
        if (items.IsValid() && !items.IsArray()) {
            corruptDetail = static_cast<uint64>(arrayIndex) << OverrideDetailShift;
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (usize at = 0; items.IsValid() && at < items.Size(); ++at) {
            const JsonValue item = items.At(at);
            const uint64 detail = static_cast<uint64>(arrayIndex) << OverrideDetailShift | at;
            const JsonValue info = exchange_detail::Member(item, ParameterInfoKey);
            const JsonValue name = exchange_detail::Member(info, InfoNameKey);
            const JsonValue association = exchange_detail::Member(info, InfoAssociationKey);
            const JsonValue index = exchange_detail::Member(info, InfoIndexKey);
            const JsonValue override = exchange_detail::Member(item, OverrideKey);
            if (!item.IsObject() || !name.IsString() || !association.IsString() ||
                !index.IsNumber() || (array.isStatic && !override.IsBool()) ||
                !ValidValue(array, item)) {
                corruptDetail = detail;
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            auto indexValue = index.TryGetInt64();
            if (association.GetString() != GlobalAssociation || !indexValue ||
                indexValue.Value() != NoParameterIndex) {
                if (auto warned =
                        out.Warn(AssetDiagnosticCode::UnsupportedSetting, detail, name.GetString());
                    !warned) {
                    return warned;
                }

                continue;
            }

            if (auto checked = out.CheckMembers(array, item, detail, name.GetString()); !checked) {
                return checked;
            }

            // static은 bOverride 참만이다(UE IsOverride).
            if (array.isStatic && !override.GetBool()) {
                continue;
            }

            // 에셋 값: null은 부모로 내려간다(UE IsValid — 이름을 쓰지 않는다).
            const bool assetValue = array.shape == ValueShape::ObjectReference ||
                                    array.shape == ValueShape::AssetReference ||
                                    array.shape == ValueShape::Font;
            const JsonValue assetJson = exchange_detail::Member(
                item, array.shape == ValueShape::Font ? FontValueKey : ParameterValueKey);
            if (assetValue && assetJson.IsNull()) {
                continue;
            }

            // 같은 이름은 UE 조회를 통과한 처음 원소만이다(UE 찾기 순서 — 대상이 없어 버리는 에셋
            // 값도 UE에서는 유효한 값이라 이름을 쓴다).
            bool earlier = false;
            for (const StringView& other : used) {
                earlier = earlier || SameIgnoreCase(other, name.GetString());
            }

            if (earlier) {
                continue;
            }

            if (auto pushed = used.TryPushBack(name.GetString()); !pushed) {
                return pushed;
            }

            // 이번 임포트에 없는 에셋 값은 경고 뒤 버린다.
            StringView assetPath;
            const AssetId* asset = nullptr;
            if (assetValue) {
                assetPath = exchange_detail::Member(assetJson, ReferencePathKey).GetString();
                asset = references.Find(assetPath);
                if (asset == nullptr) {
                    if (auto warned = out.Warn(AssetDiagnosticCode::MissingUnrealDependency, detail,
                                               name.GetString());
                        !warned) {
                        return warned;
                    }

                    continue;
                }
            }

            bool matched = false;
            for (const ParameterSite& site : sites) {
                if (site.type != array.type ||
                    !SameIgnoreCase(site.name.View(), name.GetString())) {
                    continue;
                }

                matched = true;
                if (!writer.BeginObject()) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                if (auto key = out.WriteKey(site); !key) {
                    return key;
                }

                if (auto value = out.WriteValue(array, item, assetPath, asset); !value) {
                    return value;
                }

                if (!writer.EndObject()) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (!matched) {
                if (auto warned = out.Warn(AssetDiagnosticCode::UnmatchedParameterOverride, detail,
                                           name.GetString());
                    !warned) {
                    return warned;
                }
            }
        }

        if (!writer.EndArray()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> WriteBakedOverrides(Span<const BakedOverride> overrides,
                                 const OrderedMap<String, AssetId>& references, JsonWriter& writer,
                                 Array<ExchangeSettingWarning>& warnings) noexcept {
    OverrideWriter out{writer, references, warnings, warnings.GetAllocator()};
    for (const OverrideArray& array : OverrideArrays) {
        if (!writer.Key(array.rocksKey) || !writer.BeginArray()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0;
             array.type == material::MaterialParameterType::Texture && index < overrides.Size();
             ++index) {
            if (overrides[index].site == nullptr || !writer.BeginObject()) {
                return Result<void>::Failure(overrides[index].site == nullptr
                                                 ? ErrorCode::InvalidArgument
                                                 : ErrorCode::OutOfMemory);
            }

            if (auto key = out.WriteKey(*overrides[index].site); !key) {
                return key;
            }

            if (!writer.Key(ValueField) || !writer.String(overrides[index].value) ||
                !writer.EndObject()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!writer.EndArray()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

usize CountParameterOverrides(JsonValue settings, JsonValue staticSwitches,
                              JsonValue staticMasks) noexcept {
    usize count = 0;
    for (const OverrideArray& array : OverrideArrays) {
        JsonValue items = exchange_detail::Member(settings, array.ueKey);
        if (array.shape == ValueShape::Switch && staticSwitches.IsValid()) {
            items = staticSwitches;
        } else if (array.shape == ValueShape::Mask && staticMasks.IsValid()) {
            items = staticMasks;
        }

        count += items.IsArray() ? items.Size() : 0;
    }

    return count;
}

bool IsParameterOverrideKey(StringView key) noexcept {
    for (const OverrideArray& array : OverrideArrays) {
        if (array.ueKey == key) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::exchange_detail
