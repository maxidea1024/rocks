#include <MaterialCook/SurfaceMaterialImport.h>
#include <MaterialCook/MaterialImportDependencyOpener.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <MaterialSchema/Nodes/Constants/TimeProperties.generated.h>
#include <MaterialSchema/Nodes/Math/BumpOffsetProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/SineProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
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
    explicit SurfaceGraph(AssetImportContext& context) noexcept
        : context_(context), allocator_(context.Registry().ObjectAllocator()), graph_(allocator_) {
        graph_.id = {0, 1};
        output_ = Node("Material.Output");
        material::SurfaceFromShadingModelProperties lit;
        surface_ = TypedNode("Material.SurfaceFromShadingModel", lit);
        Connect(surface_, "Result", output_, "Surface");
    }

    Result<void> Build(Material& material, Span<const SurfaceMaterialInput> inputs,
                       OutputTextures& textures, SurfaceDeformation deformation) noexcept {
        Guid displaced{};
        uint32 displacedChannel = 0;
        bool hasDisplacement = false;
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
                if (input.parallaxRatio > 0.0f) {
                    if (hasDisplacement || input.pin != "BaseColor") {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    const Guid uv = TypedNode("Material.TextureCoordinate", coord);
                    const Guid height = TypedNode("Material.TextureSample", sample);
                    Connect(uv, "Result", height, "Coordinates");
                    displaced = TypedNode("Material.BumpOffset", material::BumpOffsetProperties{});
                    Connect(uv, "Result", displaced, "Coordinate");
                    Connect(height, "A", displaced, "Height");
                    Connect(Constant(false, Vec3(input.parallaxRatio, 0, 0)), "Result", displaced,
                            "HeightRatioInput");
                    displacedChannel = input.uv;
                    hasDisplacement = true;
                }

                const auto uv = hasDisplacement && input.uv == displacedChannel
                                    ? displaced
                                    : TypedNode("Material.TextureCoordinate", coord);
                Connect(uv, "Result", sampled, "Coordinates");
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
            Connect(node, pin, rootInput ? output_ : surface_, input.pin);
        }
        if (deformation != SurfaceDeformation::None) {
            const bool foliage = deformation == SurfaceDeformation::WindFoliage;
            AddWind(foliage);
            material.traits.maxWorldPositionOffset = foliage ? 14.0f : 65.0f;
            material.traits.alwaysEvaluateWorldPositionOffset = true;
        }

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

    // 파장의 단위는 UV, 진동수는 Hz, 변위는 cm다. 주름은 U 방향으로 진행한다.
    // 주파수와 위상이 다른 두 파를 겹치고 폭 방향 위상차와 끝단의 들림을 따로 준다.
    void AddWind(bool foliage) noexcept {
        material::TextureCoordinateProperties coord;
        coord.coordinateIndex = foliage ? 1 : 0;
        const Guid uv = TypedNode("Material.TextureCoordinate", coord);
        const Guid time = TypedNode("Material.Time", material::TimeProperties{});
        const auto channel = [&](bool red) noexcept {
            material::ComponentMaskProperties mask;
            mask.r = red;
            mask.g = !red;
            auto result = TypedNode("Material.ComponentMask", mask);
            Connect(uv, "Result", result, "Input");
            return result;
        };
        const Guid u = channel(true);
        const Guid v = channel(false);
        const auto binary = [&](StringView op, Guid left, Guid right) noexcept {
            const Guid result = Node(op);
            Connect(left, "Result", result, "A");
            Connect(right, "Result", result, "B");
            return result;
        };
        const auto scale = [&](Guid source, float factor) noexcept {
            return binary("Material.Multiply", source, Constant(false, Vec3(factor, 0, 0)));
        };
        const auto wave = [&](float cycles, float twist, float hz, Vec3 displacement) noexcept {
            const Guid phase = binary("Material.Add", scale(u, cycles), scale(v, twist));
            const Guid moving = binary("Material.Add", phase, scale(time, -hz));
            const Guid sine = TypedNode("Material.Sine", material::SineProperties{});
            Connect(moving, "Result", sine, "Input");
            return binary("Material.Multiply", sine, Constant(true, displacement));
        };
        if (foliage) {
            // UV1.y는 바람이 지나가는 방향의 거리다. 같은 가지의 잎은 굽힘을 공유한다.
            const Guid sway = wave(0.0f, 0.82f, 0.44f, Vec3(3.4f, 7.3f, -1.2f));
            const Guid flutter = wave(0.17f, 3.9f, 1.87f, Vec3(-1.1f, 2.4f, 1.8f));
            const Guid wind = binary("Material.Add", sway, flutter);
            Connect(binary("Material.Multiply", u, wind), "Result", output_, "WorldPositionOffset");
            return;
        }

        const Guid swell = wave(1.18f, 0.18f, 0.86f, Vec3(39, 0, 6));
        const Guid ripple = wave(2.7f, -0.32f, 1.91f, Vec3(11, -3, 4));
        const Guid lift = wave(0.63f, 0.09f, 0.49f, Vec3(0, -4, 10));
        const Guid wind = binary("Material.Add", binary("Material.Add", swell, ripple), lift);
        Connect(binary("Material.Multiply", u, wind), "Result", output_, "WorldPositionOffset");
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
    Guid output_{};
    Guid surface_{};
    uint64 sequence_ = 0;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace surface_material_import

Result<ObjectHandle> ImportSurfaceMaterial(AssetImportContext& context, StringView key,
                                           const material::MaterialTraitsDesc& traits,
                                           Span<const SurfaceMaterialInput> inputs,
                                           SurfaceDeformation deformation) noexcept {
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
        surface_material_import::SurfaceGraph graph(context);
        if (auto built = graph.Build(*value.Value(), inputs, textures, deformation); !built) {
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
