#include <HlodBuild/HlodStandInBaker.h>

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Algorithms.h>
#include <Core/Text/NamePool.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <HlodBuild/HlodBuildKey.h>
#include <HlodBuild/HlodBuildPart.h>
#include <HlodBuildInterface/HlodBuildInput.h>
#include <HlodBuildInterface/HlodBuildOutput.h>
#include <HlodBuildInterface/HlodBuilder.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <MeshTools/StaticMeshScreenSizesBuild.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {

namespace {

constexpr StringView StandInKeyDomain = "Rocks.Hlod.StandIn";

// 이 대신만 실패한 것으로 적는다. 할당 실패는 굽기 전체를 멈춘다.
Result<bool> Refuse(HlodStandInFailure& failure, HlodStandInProblem problem, ErrorCode error,
                    AssetId asset = {}, StringView builder = {}) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(error);
    }

    failure.problem = problem;
    failure.error = error;
    failure.asset = asset;
    auto named = failure.builder.TryAssign(builder);
    return named ? Result<bool>::Success(false) : Result<bool>::Failure(named.Error());
}

HlodBuildInput InputOf(const HlodPreparedStandIn& standIn, const HlodPreparedPart& part) noexcept {
    HlodBuildInput input;
    input.sources = part.sources.View();
    input.meshes = part.meshes.View();
    input.settings = &part.settings;
    input.visibleDistance = standIn.visibleDistance;
    input.bounds = standIn.bounds;
    return input;
}

} // namespace

HlodStandInBaker::HlodStandInBaker(Allocator& allocator, EditorPackageSet& packages,
                                   platform::FileSystem& files, AssetIndex& index,
                                   const HlodBuilderTable& builders,
                                   const TargetProfile& profile) noexcept
    : allocator_(allocator), packages_(packages), builders_(builders), profile_(profile),
      meshes_(allocator, packages), hashes_(allocator, files, index) {
}

Result<void> HlodStandInBaker::Begin() noexcept {
    auto hashed = HashHlodProfile(allocator_, packages_.Registry(), profile_);
    if (!hashed) {
        return Result<void>::Failure(hashed.Error());
    }

    profileHash_ = hashed.Value();
    return Result<void>::Success();
}

Result<bool> HlodStandInBaker::Prepare(AssetId layer, Array<HlodSource>& sources,
                                       Span<const ContentHash> contents, double visibleDistance,
                                       const Box<double>& bounds, HlodPreparedStandIn& out,
                                       HlodStandInFailure& failure) noexcept {
    out.parts.Clear();
    out.visibleDistance = visibleDistance;
    out.bounds = bounds;
    auto read = OpenLayer(layer, sources, out, failure);
    if (!read || !read.Value()) {
        return read;
    }

    for (HlodPreparedPart& part : out.parts) {
        auto known = ReadMeshes(part, failure);
        if (!known || !known.Value()) {
            return known;
        }
    }

    auto made = MakeKey(contents, out);
    return made ? Result<bool>::Success(true) : Result<bool>::Failure(made.Error());
}

Result<bool> HlodStandInBaker::OpenLayer(AssetId layer, Array<HlodSource>& sources,
                                         HlodPreparedStandIn& out,
                                         HlodStandInFailure& failure) noexcept {
    const auto refuse = [&](ErrorCode error) noexcept {
        return Refuse(failure, HlodStandInProblem::LayerUnreadable, error, layer);
    };
    OpenedPackages opened(allocator_, packages_);
    if (auto begun = opened.Begin(); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    auto package = packages_.Open(layer);
    if (!package) {
        return refuse(package.Error());
    }

    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto object = registry.FindChild(access, package.Value(), "");
    if (!object) {
        return refuse(object.Error());
    }

    auto borrowed = registry.Resolve<HlodLayerAsset>(access, object.Value());
    auto value =
        borrowed ? borrowed.Value().Get() : Result<HlodLayerAsset*>::Failure(borrowed.Error());
    return value ? ReadLayer(*value.Value(), sources, out, failure) : refuse(value.Error());
}

Result<bool> HlodStandInBaker::ReadLayer(const HlodLayerAsset& layer, Array<HlodSource>& sources,
                                         HlodPreparedStandIn& out,
                                         HlodStandInFailure& failure) noexcept {
    out.castShadow = layer.castShadow;
    NamePool* names = packages_.Registry().Names();
    if (names == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto custom = names->Acquire(layer.customBuilder);
    if (!custom) {
        return Result<bool>::Failure(custom.Error());
    }

    Array<HlodBuildPart> parts(allocator_);
    if (auto split = SplitHlodSources(
            allocator_, HlodLayerBuilderName(layer.kind, custom.Value().View()), sources, parts);
        !split) {
        return Result<bool>::Failure(split.Error());
    }

    for (HlodBuildPart& part : parts) {
        HlodPreparedPart prepared(allocator_);
        prepared.builder = builders_.Find(part.builder.View());
        if (prepared.builder == nullptr) {
            return Refuse(failure, HlodStandInProblem::BuilderMissing, ErrorCode::NotFound, {},
                          part.builder.View());
        }

        if (auto read = prepared.builder->ReadSettings(layer, packages_.Registry().Types(),
                                                       allocator_, prepared.settings);
            !read) {
            return Refuse(failure, HlodStandInProblem::BuildFailed, read.Error(), {},
                          part.builder.View());
        }

        prepared.sources = Move(part.sources);
        if (auto added = out.parts.TryPushBack(Move(prepared)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> HlodStandInBaker::ReadMeshes(HlodPreparedPart& part,
                                          HlodStandInFailure& failure) noexcept {
    Array<AssetId> meshes(allocator_);
    for (const HlodSource& source : part.sources) {
        if (source.mesh.IsNull()) {
            continue;
        }

        if (auto added = meshes.TryPushBack(source.mesh); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    algo::Sort(meshes.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    for (usize index = 0; index < meshes.Size(); ++index) {
        const AssetId mesh = meshes[index];
        if (index > 0 && meshes[index - 1] == mesh) {
            continue;
        }

        // 해시를 먼저 구해야 읽는 사이에 바뀐 것도 CheckUnchanged가 찾는다.
        auto content = hashes_.Mesh(mesh);
        if (!content) {
            return Refuse(failure, HlodStandInProblem::SourceMissing, content.Error(), mesh);
        }

        if (auto read = meshes_.Read(mesh); !read) {
            return Refuse(failure, HlodStandInProblem::SourceMissing, read.Error(), mesh);
        }

        HlodMeshFacts facts(allocator_);
        facts.mesh = mesh;
        facts.content = content.Value();
        (void)meshes_.Find(mesh, facts.bounds);
        facts.hasPolyte = profile_.polyte && meshes_.UsesPolyte(mesh);
        if (auto added = part.meshes.TryPushBack(Move(facts)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

// 몫이 하나여도 같은 길로 만든다. 나누는 규칙이 바뀌어 몫의 수가 달라지면 key도 달라진다.
Result<void> HlodStandInBaker::MakeKey(Span<const ContentHash> contents,
                                       HlodPreparedStandIn& out) noexcept {
    NuggetKeyWriter writer;
    writer.WriteString(StandInKeyDomain);
    writer.WriteList(contents.Size());
    for (const ContentHash& content : contents) {
        writer.WriteDigest(content);
    }

    writer.WriteList(out.parts.Size());
    for (const HlodPreparedPart& part : out.parts) {
        auto key = MakeHlodBuildKey(allocator_, packages_.Registry(), *part.builder,
                                    InputOf(out, part), out.castShadow, profileHash_);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        writer.WriteDigest(key.Value());
    }

    auto key = writer.Finish();
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    out.key = key.Value();
    return Result<void>::Success();
}

Result<bool> HlodStandInBaker::Bake(HlodPreparedStandIn& prepared, Array<HlodOutputComponent>& out,
                                    HlodStandInFailure& failure) noexcept {
    HlodBuildOutput built(allocator_);
    for (HlodPreparedPart& part : prepared.parts) {
        if (part.builder->UsesLodScreenSizes(part.settings)) {
            auto read = ReadScreenSizes(part, failure);
            if (!read || !read.Value()) {
                return read;
            }
        }

        if (auto done = part.builder->Build(allocator_, InputOf(prepared, part), built); !done) {
            return Refuse(failure, HlodStandInProblem::BuildFailed, done.Error(), {},
                          part.builder->Name());
        }
    }

    for (const HlodPreparedPart& part : prepared.parts) {
        auto same = CheckUnchanged(part, failure);
        if (!same || !same.Value()) {
            return same;
        }
    }

    if (auto reserved = out.TryReserve(out.Size() + built.components.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (HlodOutputComponent& component : built.components) {
        (void)out.TryPushBack(Move(component));
    }

    return Result<bool>::Success(true);
}

// 바뀐 내용으로 구운 결과에 옛 key가 붙지 않게 한다.
Result<bool> HlodStandInBaker::CheckUnchanged(const HlodPreparedPart& part,
                                              HlodStandInFailure& failure) noexcept {
    for (const HlodMeshFacts& facts : part.meshes) {
        auto same = hashes_.IsMeshUnchanged(facts.mesh);
        if (!same) {
            return Refuse(failure, HlodStandInProblem::SourceChanged, same.Error(), facts.mesh);
        }

        if (!same.Value()) {
            return Refuse(failure, HlodStandInProblem::SourceChanged, ErrorCode::Busy, facts.mesh);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> HlodStandInBaker::ReadScreenSizes(HlodPreparedPart& part,
                                               HlodStandInFailure& failure) noexcept {
    uint64 opens = 0;
    EditorDependencyOpener opener(packages_, opens);
    for (HlodMeshFacts& facts : part.meshes) {
        OpenedPackages opened(allocator_, packages_);
        if (auto begun = opened.Begin(); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        CookContext context;
        context.allocator = &allocator_;
        context.registry = &packages_.Registry();
        context.access = packages_.Access();
        context.index = packages_.Index();
        context.profile = &profile_;
        context.dependencies = &opener;
        if (auto built = BuildStaticMeshScreenSizes(context, facts.mesh, facts.lodScreenSizes);
            !built) {
            return Refuse(failure, HlodStandInProblem::SourceMissing, built.Error(), facts.mesh);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
