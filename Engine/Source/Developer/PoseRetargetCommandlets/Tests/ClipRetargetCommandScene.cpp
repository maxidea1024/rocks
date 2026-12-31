#include "ClipRetargetCommandScene.h"

#include <Base/InitializerList.h>
#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Test.h>
#include <stdio.h>

namespace rocks::commandlet_test {

using namespace rocks::commandlet_host;
using clip_retarget_test::ClipRetargetBatchScene;

ClipRetargetCommandScene::ClipRetargetCommandScene(const char* tag,
                                                   ClipRetargetBatchScene& content) noexcept
    : project(tag), captured(allocator) {
    context.allocator = &allocator;
    context.modules = &test::ProcessModules();
    context.typeHooks.registerHooks = &RegisterProductTypeHooks;
    content.Write(build::CurrentEngineVersion());
    ready = project.ready && content.ready;
    for (const StringView folder : {"Content", "Content/Rigs", "Content/Bodies", "Content/Anims",
                                    "Content/Anims/Walk", "Content/Anims/Jump", "Content/Empty"}) {
        ready = ready && project.MakeDirectory(folder);
    }

    for (const ClipRetargetBatchScene::Entry& entry : content.entries) {
        const StringView bytes(reinterpret_cast<const char*>(entry.bytes.Data()),
                               entry.bytes.Size());
        ready = ready && project.WriteFile(entry.file.View(), bytes);
    }
}

int32 ClipRetargetCommandScene::RunOnly(Span<const StringView> given) noexcept {
    captured.out.Clear();
    captured.error.Clear();
    CommandletOutput output = captured.Output();
    auto code = RunClipRetargetCommand(&context, given, output);
    return code ? code.Value() : -1;
}

int32 ClipRetargetCommandScene::Run(std::initializer_list<StringView> given) noexcept {
    String projectArgument(allocator);
    CHECK((projectArgument.TryAssign("--project=") &&
           projectArgument.TryAppend(project.root.Root())));
    const StringView usual[] = {
        "--retarget=/Game/Rigs/HumanToDwarf", "--source-mesh=/Game/Bodies/Human",
        "--target-mesh=/Game/Bodies/Dwarf", "--suffix=_Dwarf", projectArgument.View()};
    Array<StringView> args(allocator);
    CHECK((args.TryAppend(usual) &&
           args.TryAppend(Span<const StringView>(given.begin(), given.size()))));
    return RunOnly(args.View());
}

bool ClipRetargetCommandScene::Hold(EditSession& session) noexcept {
    auto failure = Result<int32>::Success(1);
    CommandletOutput output = captured.Output();
    return OpenSession(output, allocator, "clip-retarget-test", project.root.Root(), StringView(),
                       StringView(), true, session, failure);
}

template <typename Use>
void ClipRetargetCommandScene::ReadClip(StringView path, Use use) noexcept {
    EditSession session(context);
    auto failure = Result<int32>::Success(1);
    CommandletOutput output = captured.Output();
    AssetId id;
    const bool isOpen =
        OpenSession(output, allocator, "clip-retarget-test", project.root.Root(), StringView(),
                    StringView(), false, session, failure) &&
        ResolveAssetArgument(output, allocator, "clip-retarget-test", session, path, id, failure);
    REQUIRE(isOpen);

    EditorPackageSet& packages = session.service->Packages();
    auto package = packages.Open(id);
    auto handle = package ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                          : Result<ObjectHandle>::Failure(package.Error());
    const auto* const clip =
        handle ? asset_test::Pointer<AnimationClip>(packages.Registry(), handle.Value()) : nullptr;
    REQUIRE(clip != nullptr);
    ClipSource source(allocator);
    REQUIRE(LoadClipSource(clip->source, *packages.Find(id)->store, session.types.Names(), source));
    use(source, session.types.Names());
}

usize ClipRetargetCommandScene::TrackCount(StringView path) noexcept {
    usize count = 0;
    ReadClip(path, [&](const ClipSource& source, const NamePool&) noexcept {
        count = source.tracks.Size();
    });
    return count;
}

Vec3 ClipRetargetCommandScene::FirstTranslation(StringView path, StringView bone) noexcept {
    Vec3 found = Vec3::Zero();
    bool isFound = false;
    ReadClip(path, [&](const ClipSource& source, const NamePool& names) noexcept {
        const auto name = names.TryFind(bone);
        for (const ClipTrack& track : source.tracks) {
            if (name && track.bone == name.Value()) {
                found = track.translation[0];
                isFound = true;
            }
        }
    });
    CHECK(isFound);
    return found;
}

bool ClipRetargetCommandScene::IsSaying(StringView text) noexcept {
    const bool isSame = StringView(captured.out.View()) == text;
    if (!isSame) {
        printf("%.*s%.*s", static_cast<int>(captured.out.ByteCount()), captured.out.Data(),
               static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    return isSame;
}

bool ClipRetargetCommandScene::IsFailingWith(StringView text) noexcept {
    const bool isFound = StringView(captured.error.View()).Contains(text);
    if (!isFound) {
        printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    return isFound;
}

bool ClipRetargetCommandScene::Has(StringView file) noexcept {
    auto path = TryFormat(allocator, "Content/{}", file);
    return path && project.Exists(path.Value().View());
}

} // namespace rocks::commandlet_test
