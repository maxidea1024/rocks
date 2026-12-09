#include <MaterialCook/SurfaceMaterialImport.h>
#include <MaterialCook/MaterialImportDependencyOpener.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <ObjectSerialization/StructRecord.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace surface_material_import {

struct Reference {
    AssetId id;
    ObjectHandle package;
};

// 아직 색인에 게시되지 않은 텍스처 패키지를 그래프 참조 동기화에 제공한다.
class OutputTextures final : public CookDependencyOpener {
public:
    explicit OutputTextures(AssetImportContext& context) noexcept
        : references(context.Registry().ObjectAllocator()) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic*) noexcept override {
        for (const auto& ref : references) {
            if (ref.id == id) {
                return Result<ObjectHandle>::Success(ref.package);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Array<Reference> references;
};

class SurfaceGraph {
public:
    SurfaceGraph(AssetImportContext& context, const SurfaceToonSettings* toon) noexcept
        : context_(context), allocator_(context.Registry().ObjectAllocator()), graph_(allocator_),
          toon_(toon) {
        graph_.id = {0, 1};
        output_ = Node("Material.Output");
        material::SurfaceFromShadingModelProperties lit;
        surface_ = toon_ ? Node("Material.SurfaceUnlit")
                         : TypedNode("Material.SurfaceFromShadingModel", lit);
    }

    Result<void> Build(Material& material, Span<const SurfaceMaterialInput> inputs,
                       OutputTextures& textures) noexcept {
        Guid surfaceResult = surface_;
        for (const auto& input : inputs) {
            auto node = Constant(input.vector, input.factor);
            StringView pin = "Result";
            if (!input.texture.IsNull()) {
                auto outer = context_.Registry().GetOutermost(context_.Access(), input.texture);
                if (!outer) {
                    return Result<void>::Failure(outer.Error());
                }

                auto package =
                    context_.Registry().Resolve<Package>(context_.Access(), outer.Value());
                if (!package) {
                    return Result<void>::Failure(package.Error());
                }

                auto pointer = package.Value().Get();
                if (!pointer) {
                    return Result<void>::Failure(pointer.Error());
                }

                const auto id = pointer.Value()->Id();
                if (auto added = textures.references.TryPushBack({id, outer.Value()}); !added) {
                    return added;
                }
                material::TextureSampleProperties sample(allocator_);
                sample.texture.assetId = id;
                sample.texture.expectedClass = Intern("Texture2D");
                sample.samplerType = input.sampler;
                auto sampled = TypedNode("Material.TextureSample", sample);
                material::TextureCoordinateProperties coord;
                coord.coordinateIndex = static_cast<int32>(input.uv);
                Connect(TypedNode("Material.TextureCoordinate", coord), "Result", sampled,
                        "Coordinates");
                auto multiply = Node("Material.Multiply");
                Connect(sampled, input.channel, multiply, "A");
                Connect(node, pin, multiply, "B");
                node = multiply;
            }

            if (input.multiplyVertexColor) {
                auto multiply = Node("Material.Multiply");
                Connect(node, pin, multiply, "A");
                Connect(Node("Material.VertexColor"), input.vector ? "Result" : "A", multiply, "B");
                node = multiply;
            }

            if (input.bias != Vec3{}) {
                auto add = Node("Material.Add");
                Connect(node, pin, add, "A");
                Connect(Constant(input.vector, input.bias), pin, add, "B");
                node = add;
            }

            const bool rootInput = input.pin == "Opacity" || input.pin == "OpacityMask" ||
                                   input.pin == "AmbientOcclusion";
            if (toon_ && input.pin == "BaseColor") {
                if (auto connected = ConnectToon(node); !connected) {
                    return connected;
                }
            } else if (toon_ && input.pin == "Opacity") {
                // 툰 표면의 알파는 SurfaceWeight를 통해 반투명 pass의 coverage로 보낸다.
                surfaceResult = Node("Material.SurfaceWeight");
                Connect(surface_, "Result", surfaceResult, "A");
                Connect(node, pin, surfaceResult, "Weight");
            } else {
                Connect(node, pin, rootInput ? output_ : surface_, input.pin);
            }
        }
        Connect(surfaceResult, "Result", output_, "Surface");
        nodegraph::GraphDocument document(allocator_);
        document.domain = Intern("Material");
        document.mainGraph = graph_.id;
        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        if (auto stored = document.graphs.TryPushBack(Move(graph_)); !stored) {
            return stored;
        }

        material.graph = Move(document);
        return Result<void>::Success();
    }

private:
    Result<void> ConnectToon(Guid color) noexcept {
        // 원본의 half-Lambert 색 단계와 시점에 따른 림을 Rocks 픽셀 문맥에서 평가한다.
        constexpr StringView code = R"hlsl(
            float3 n = normalize(SurfaceNormal);
            float3 v = normalize(CameraDirection);
            float3 l = normalize(KeyDirection);
            float halfLambert = saturate(dot(n, l) * 0.5 + 0.5);
            float facing = saturate(dot(n, v));
            float band = saturate(halfLambert + 0.14 * facing);
            float shade = smoothstep(Bands.y - Bands.z, Bands.y, band);
            float light = smoothstep(Bands.x - Bands.z, Bands.x, band);
            float3 color = lerp(DeepShade, FirstShade, shade);
            color = lerp(color, float3(1.0, 1.0, 1.0), light);
            float rim = smoothstep(Rim.x, Rim.x + Rim.y, 1.0 - facing);
            float rimLight = 0.35 + 0.65 * saturate(dot(n, l) + 0.35);
            return BaseTexture * color + RimTint * (rim * Rim.z * rimLight);
        )hlsl";
        material::CustomHlslProperties properties(allocator_);
        if (auto assigned = properties.code.TryAssign(code); !assigned) {
            return assigned;
        }

        struct ToonInput {
            StringView name;
            Guid source;
        };
        const ToonInput inputs[] = {
            {"BaseTexture", color},
            {"SurfaceNormal", Node("Material.VertexNormal")},
            {"CameraDirection", Node("Material.CameraVector")},
            {"KeyDirection", Constant(true, toon_->lightDirection)},
            {"DeepShade", Constant(true, toon_->deepShadeColor)},
            {"FirstShade", Constant(true, toon_->shadeColor)},
            {"RimTint", Constant(true, toon_->rimColor)},
            {"Bands", Constant(true, toon_->bands)},
            {"Rim", Constant(true, toon_->rim)},
        };
        for (const auto& input : inputs) {
            material::CustomInput binding;
            binding.inputName = Intern(input.name);
            if (auto added = properties.inputs.TryPushBack(binding); !added) {
                return added;
            }
        }

        const auto shade = TypedNode("Material.CustomHlsl", properties);
        for (const auto& input : inputs) {
            Connect(input.source, "Result", shade, input.name);
        }

        Connect(shade, "Result", surface_, "EmissiveColor");
        return Result<void>::Success();
    }

    Name Intern(StringView text) noexcept {
        auto value = context_.Registry().Names()->TryIntern(text);
        if (!value) {
            error_ = value.Error();
            return {};
        }

        return value.Value();
    }

    Guid Node(StringView type) noexcept {
        nodegraph::GraphNode node(allocator_);
        const Guid id{1, ++sequence_};
        node.id = id;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        if (auto added = graph_.nodes.TryPushBack(Move(node)); !added) {
            error_ = added.Error();
        }

        return id;
    }

    template <class T>
    Guid TypedNode(StringView type, const T& props) noexcept {
        const auto id = Node(type);
        if (error_ != ErrorCode::None) {
            return {};
        }
        auto& registry = context_.Registry();
        auto lease = registry.Types().AcquireValueType(GeneratedType<T>::Id(), TypeKind::Struct);
        if (!lease) {
            error_ = lease.Error();
            return {};
        }

        auto bytes =
            SaveStructRecord(allocator_, registry, context_.Access(), lease.Value(), &props);
        if (!bytes) {
            error_ = bytes.Error();
            return {};
        }
        graph_.nodes[graph_.nodes.Size() - 1].properties.bytes = Move(bytes.Value());
        return id;
    }

    Guid Constant(bool vector, Vec3 factor) noexcept {
        if (vector) {
            material::Constant3Properties props;
            props.constant = {factor.x, factor.y, factor.z, 1};
            return TypedNode("Material.Constant3", props);
        }
        material::ConstantProperties props;
        props.r = factor.x;
        return TypedNode("Material.Constant", props);
    }

    void Connect(Guid from, StringView out, Guid to, StringView in) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = Intern(out);
        edge.toNode = to;
        edge.toPin = Intern(in);
        if (auto added = graph_.edges.TryPushBack(edge); !added) {
            error_ = added.Error();
        }
    }

    AssetImportContext& context_;
    Allocator& allocator_;
    nodegraph::Graph graph_;
    const SurfaceToonSettings* toon_;
    Guid output_{};
    Guid surface_{};
    uint64 sequence_ = 0;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace surface_material_import

Result<ObjectHandle> ImportSurfaceMaterial(AssetImportContext& context, StringView key,
                                           const material::MaterialTraitsDesc& traits,
                                           Span<const SurfaceMaterialInput> inputs,
                                           const SurfaceToonSettings* toon) noexcept {
    using Out = Result<ObjectHandle>;
    if (!context.Registry().Names()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto output = context.Output(key, TypeIdOf<Material>());
    if (!output) {
        return output;
    }
    surface_material_import::OutputTextures textures(context);
    {
        auto material =
            context.Registry().ResolveForWrite<Material>(context.Access(), output.Value());
        if (!material) {
            return Out::Failure(material.Error());
        }

        auto value = material.Value().Get();
        if (!value) {
            return Out::Failure(value.Error());
        }
        value.Value()->traits = traits;
        surface_material_import::SurfaceGraph graph(context, toon);
        if (auto built = graph.Build(*value.Value(), inputs, textures); !built) {
            return Out::Failure(built.Error());
        }
    }
    MaterialCookGatherContext gather{&context.Registry(), context.Access(), &textures};
    bool changed = false;
    if (auto sync = SyncMaterialReferences(gather, output.Value(), changed); !sync) {
        return Out::Failure(sync.Error());
    }

    return output;
}

} // namespace rocks
