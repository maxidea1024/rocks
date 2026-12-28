#pragma once

#include "ClipRetargetScene.h"

#include <AssetDatabase/Tests/AssetDatabaseTestSupport.h>
#include <PoseRetarget/Tests/RetargetAllSteps.h>
#include <PoseRetarget/Tests/RetargetProfileScene.h>

#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/AssetId.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>
#include <PoseRetargetTools/ClipRetargetRequest.h>

namespace rocks::clip_retarget_test {

// 앞서 옮긴 에셋에 적어 두는 배율이다. 새로 쓴 것은 1이다.
inline constexpr float OldRate = 3.0f;

// source의 줄이다. 없으면 nullptr이다.
const ClipRetargetItem* FindItem(const ClipRetargetPlan& plan, AssetId source) noexcept;

// 클립 여럿을 옮기는 시험의 에셋이다: 크기가 다른 두 사람의 뼈대와 메시, 리타깃 에셋, 클립.
// 채운 뒤에 Write로 파일의 byte를 만들고 ClipRetargetProject가 그것을 프로젝트에 놓는다. 실패는
// ready가 거짓이 된다.
//
//   ClipRetargetBatchScene scene("name");
//   scene.AddClip("Walk");                 // /Game/Anims/Walk
//   scene.Write();
//   REQUIRE(scene.ready);
//   ClipRetargetProject project(scene);
class ClipRetargetBatchScene {
public:
    static constexpr uint32 Keys = 5;

    // 프로젝트에 놓을 에셋 하나다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : path(allocator), file(allocator), bytes(allocator) {
        }

        AssetId id;
        RootRef<Object> root;
        ObjectHandle package;
        ObjectHandle asset;
        // 논리 경로와 프로젝트 폴더에서 잰 파일의 경로다.
        String path;
        String file;
        Array<uint8> bytes;
    };

    // hasEveryStep이면 모든 종류의 step을 넣고, 아니면 골반과 사슬만 옮긴다.
    explicit ClipRetargetBatchScene(const char* tag, bool hasEveryStep = false) noexcept;

    // /Game/Anims/<name>에 무작위 pose를 keys개 담은 클립을 더한다. 준 pointer로 설정을 바꾼다.
    AnimationClip* AddClip(StringView name, uint32 keys = Keys) noexcept;

    // clip이 base를 기준으로 삼는 가산 클립이 되게 한다. base가 비어 있으면 참조를 비운다.
    void SetBase(StringView clip, StringView base) noexcept;
    // name은 클립이나 컴포지션이다.
    void SetSkeleton(StringView name, ObjectHandle skeleton) noexcept;

    // /Game/Anims/<name>에 clips를 처음부터 끝까지 차례로 이어 붙인 컴포지션을 더한다. 준 pointer로
    // 설정을 바꾼다.
    AnimationComposition* AddComposition(StringView name, Span<const StringView> clips) noexcept;

    // 다른 타입의 에셋을 /Game/Anims/<name>에 더한다.
    void AddOther(StringView name) noexcept;

    // 모든 에셋의 byte를 만든다. 다시 부르면 고친 것으로 다시 만든다. version은 저장한 엔진이다.
    void Write(EngineVersion version = asset_test::TestEngineVersion) noexcept;

    Entry& Find(StringView name) noexcept;
    AssetId Id(StringView name) noexcept {
        return Find(name).id;
    }

    SkeletalMesh& Mesh(RetargetSide side) noexcept;
    Skeleton& SkeletonOf(RetargetSide side) noexcept;

    Allocator& Memory() noexcept {
        return assets.env.allocator;
    }

    // 리타깃 에셋과 두 메시를 채운 요청이다.
    ClipRetargetRequest Request(Span<const AssetId> clips) noexcept;

    // name 클립의 키로 채운 계산 장면이다. 파일을 거치지 않은 결과와 견줄 때 쓴다.
    void FillKeys(StringView name, ClipRetargetScene& scene) noexcept;

    retarget_test::RetargetProfileScene assets;
    Optional<retarget_test::AllRetargetSteps> steps;
    MemoryBulkSource bulk;
    Array<Entry> entries;
    asset_database_test::TempProject root;
    String engineRoot;
    ProjectLayout layout;
    AssetTypeHookTable hooks;
    asset_database_test::ManualAssetClock clock;
    AssetDatabaseLock lock;
    RandomStream random;
    bool ready = false;

private:
    // type의 에셋 하나짜리 패키지를 만들어 folder/name에 더한다.
    ObjectHandle AddAsset(StringView folder, StringView name, TypeId type) noexcept;
    void AddEntry(StringView folder, StringView name, AssetId id, ObjectHandle package,
                  ObjectHandle asset, RootRef<Object> root) noexcept;
    void AddRetarget() noexcept;
    void AddBody(RetargetSide side) noexcept;
    void AddSteps() noexcept;
    void StoreKeys(AnimationClip& clip, uint32 keys) noexcept;
};

} // namespace rocks::clip_retarget_test
