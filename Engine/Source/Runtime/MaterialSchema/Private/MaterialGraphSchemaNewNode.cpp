#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 메뉴로 만드는 새 노드의 속성이다(Docs/Design/MaterialEditor 5.8절 ME1e 세부 2 — UE
// UMaterialEditingLibrary::CreateMaterialExpressionEx, MaterialEditingLibrary.cpp:680–810).
namespace rocks::material {

namespace {

// 파라미터 이름 필드와 식별 필드다(19.13.2절 — UE ParameterName·ExpressionGUID).
constexpr StringView ParameterNameField = "parameterName";
constexpr StringView ParameterIdField = "parameterId";
// 이름이 없을 때의 파라미터 기본 이름이다(UE UMaterialExpressionParameter::ParameterDefaultName).
constexpr StringView ParameterDefaultName = "Param";
// 함수 입출력 노드의 식별 필드다(UE FunctionInput·FunctionOutput Id — ConditionallyGenerateId).
constexpr StringView FunctionIdField = "id";

// 새 노드에서 id를 새로 받는 함수 입출력 종류다(UE ConditionallyGenerateId(true) — LayerOutput은
// FunctionOutput 파생).
constexpr StringView FunctionIdTypes[] = {"Material.FunctionInput", "Material.FunctionOutput",
                                          "Material.LayerOutput"};

// UE가 "가장 흔한 쓰임"으로 새 노드에서 켜는 bool 칸이다(기본값은 기존 콘텐츠 때문에 바꾸지 않는다
// — MaterialEditingLibrary.cpp ComponentMask R·G, StaticComponentMaskParameter DefaultR).
struct MaterialNewNodeBool {
    StringView type;
    StringView field;
};

constexpr MaterialNewNodeBool NewNodeBools[] = {
    {"Material.ComponentMask", "r"},
    {"Material.ComponentMask", "g"},
    {"Material.StaticComponentMaskParameter", "defaultR"},
};

// 남은 후속(머티리얼 에디터 5.8절 ME1e 세부 3): UE는 TransformPosition을 Local → World로 만든다.
// enum 칸이라 NodePropertyWriter에 enum 쓰기가 생기면 넣는다. 머티리얼 층 TODO 표기는 MPQ 선행
// 전용이라(19.2.1절) 산문으로 둔다.

// 같은 종류가 아니어도 이름이 겹치는 파라미터 짝이다(UE HasClassAndNameCollision 재정의 —
// ScalarParameter는 아틀라스 위치로 쓰는 CurveAtlasRowParameter와, VectorParameter는 채널
// 마스크로 쓰는 ChannelMaskParameter와 겹친다. MaterialExpressions.cpp:8170·8573).
struct MaterialParameterCollisionPair {
    StringView first;
    StringView second;
};

constexpr MaterialParameterCollisionPair ParameterCollisionPairs[] = {
    {"Material.ScalarParameter", "Material.CurveAtlasRowParameter"},
    {"Material.VectorParameter", "Material.ChannelMaskParameter"},
};

bool IsFunctionIdType(StringView type) noexcept {
    for (StringView candidate : FunctionIdTypes) {
        if (candidate == type) {
            return true;
        }
    }

    return false;
}

// 새 노드 종류 created와 문서 노드 종류 existing의 파라미터 이름이 겹칠 수 있는지다(UE 기본
// 같은 클래스 + 위 짝).
bool ParameterTypesCollide(StringView created, StringView existing) noexcept {
    if (created == existing) {
        return true;
    }

    for (const MaterialParameterCollisionPair& pair : ParameterCollisionPairs) {
        if ((pair.first == created && pair.second == existing) ||
            (pair.first == existing && pair.second == created)) {
            return true;
        }
    }

    return false;
}

// 문서 전체(모든 그래프)에서 created 종류와 겹치는 노드의 파라미터 이름을 names에 모은다. 읽지
// 못하는 노드(손상·다른 schema 판)는 오류다 — 겹침을 모르는 채 이름을 정하지 않는다.
Result<void> CollectParameterNames(const nodegraph::GraphReadView& view,
                                   const MaterialNodeCatalog& catalog, StringView created,
                                   Allocator& allocator, Array<String>& names) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* existing = catalog.Find(node.type);
            if (existing == nullptr || existing->propertiesSchema == nullptr ||
                !ParameterTypesCollide(created, existing->type)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), existing->propertiesSchema());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto name = reader.Value().ReadText(ParameterNameField);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            String copied(allocator);
            if (auto appended = copied.TryAppend(name.Value()); !appended) {
                return appended;
            }

            if (auto pushed = names.TryPushBack(Move(copied)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// UE FName 같음처럼 ASCII 대소문자를 가리지 않는다("param"과 "Param"은 겹친다).
bool ParameterNameTaken(const Array<String>& names, StringView name) noexcept {
    for (const String& existing : names) {
        if (EqualsIgnoringAsciiCase(existing.View(), name)) {
            return true;
        }
    }

    return false;
}

// base가 겹치지 않으면 base, 겹치면 "base_1"·"base_2"…를 out에 담는다(UE
// ValidateParameterNameInternal — FName 번호 2부터 붙이며 "_1"로 보인다). 이름 N개면 N + 1번
// 안에 끝난다.
Result<void> UniqueParameterName(const Array<String>& names, StringView base,
                                 StringBuilder<>& out) noexcept {
    out.Clear();
    if (auto copied = out.TryAppend(base); !copied) {
        return copied;
    }

    for (uint32 suffix = 1; ParameterNameTaken(names, out.View()); ++suffix) {
        out.Clear();
        if (auto formatted = out.TryAppendFormat("{}_{}", base, suffix); !formatted) {
            return formatted;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MaterialGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                                         const nodegraph::NodeTypeDescriptor& type,
                                                         nodegraph::GraphIdSource* ids,
                                                         Allocator& allocator,
                                                         Array<uint8>& out) const noexcept {
    out.Clear();
    const MaterialNodeDefinition* definition = catalog_.Find(type.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = definition->propertiesSchema();
    nodegraph::NodePropertyWriter writer(allocator, schema);
    const bool parameter = HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter);
    // 파라미터 이름은 겹침 피하기를 거쳐 따로 쓴다(문서에 넣는 노드만 — ids가 있을 때).
    const bool uniqueName = parameter && ids != nullptr;
    StringView parameterBase = ParameterDefaultName;
    for (const MaterialPropertyTextDefault& entry : definition->textDefaults) {
        if (uniqueName && entry.field == ParameterNameField) {
            parameterBase = entry.text;
            continue;
        }

        if (auto written = writer.WriteText(entry.field, entry.text); !written) {
            return written;
        }
    }

    if (uniqueName) {
        Array<String> names(allocator);
        if (auto collected =
                CollectParameterNames(view, catalog_, definition->type, allocator, names);
            !collected) {
            return collected;
        }

        StringBuilder<> name(allocator);
        if (auto made = UniqueParameterName(names, parameterBase, name); !made) {
            return made;
        }

        if (auto written = writer.WriteText(ParameterNameField, name.View()); !written) {
            return written;
        }

        auto id = ids->Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto written = writer.WriteGuid(ParameterIdField, id.Value()); !written) {
            return written;
        }
    }

    if (ids != nullptr && IsFunctionIdType(definition->type)) {
        auto id = ids->Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto written = writer.WriteGuid(FunctionIdField, id.Value()); !written) {
            return written;
        }
    }

    for (const MaterialNewNodeBool& entry : NewNodeBools) {
        if (entry.type != definition->type) {
            continue;
        }

        if (auto written = writer.WriteBool(entry.field, true); !written) {
            return written;
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

Span<const StringView>
MaterialGraphSchema::NodeIdentityFields(const nodegraph::NodeTypeDescriptor& type) const noexcept {
    // WriteNewNodeProperties가 ids로 정하는 필드다.
    static constexpr StringView ParameterFields[] = {ParameterNameField, ParameterIdField};
    static constexpr StringView FunctionFields[] = {FunctionIdField};
    const MaterialNodeDefinition* definition = catalog_.Find(type.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return {};
    }

    if (HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter)) {
        return ParameterFields;
    }

    return IsFunctionIdType(definition->type) ? Span<const StringView>(FunctionFields)
                                              : Span<const StringView>();
}

} // namespace rocks::material
