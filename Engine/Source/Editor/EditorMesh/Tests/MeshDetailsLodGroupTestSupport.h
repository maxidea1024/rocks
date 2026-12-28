#pragma once

#include "MeshDetailsApplyTestSupport.h"

#include <TargetProfiles/TargetProfile.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>

// 정적 메시 LOD 그룹 시험이 함께 쓰는 자리다(Docs/Design/MeshAnimationAssets 5.8.4절).
namespace mesh_details_test {

inline constexpr StringView LodGroupFields[] = {"lodGroup"};
inline constexpr uint32 SmallPropLods = 2;
inline constexpr float SmallPropPercent = 0.5f;
inline constexpr int32 SmallPropLightMap = 64;
inline constexpr uint32 CrowdLods = 3;

// Box의 그룹 이름만 쓴다.
inline bool SetGroupName(Scene& scene, StringView name) noexcept {
    const Name group = scene.Intern(name);
    return scene.EditBox(LodGroupFields, [&](StaticMesh& mesh) noexcept { mesh.lodGroup = group; });
}

// 그룹 둘(SmallProp·Crowd)인 호스트 프로파일을 주고, LOD 그룹 물음 하나를 잡아 두고 시험이 답한다.
struct LodGroupQuestion {
    explicit LodGroupQuestion(Details& details) noexcept : layout(details.layout) {
        layout->SetProfileReader(
            MeshDetailsLayout::ProfileReader::CreateRaw(this, &LodGroupQuestion::Read));
        layout->SetLodGroupHook(
            MeshDetailsLayout::LodGroupHook::CreateRaw(this, &LodGroupQuestion::Ask));
    }

    ~LodGroupQuestion() noexcept {
        layout->SetProfileReader({});
        layout->SetLodGroupHook({});
    }

    static bool Add(TargetProfile& profile, StringView name, MeshLodGroup&& group) noexcept {
        String key(profile.meshLodGroups.GetAllocator());
        return key.TryAssign(name) &&
               profile.meshLodGroups.InsertOrAssign(Move(key), Move(group)).IsOk();
    }

    Result<void> Read(TargetProfile& profile) noexcept {
        ++reads;
        if (fails) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Allocator& allocator = profile.meshLodGroups.GetAllocator();
        MeshLodGroup small(allocator);
        small.lodCount = SmallPropLods;
        small.lodPercentTriangles = SmallPropPercent;
        small.lightMapResolution = SmallPropLightMap;
        MeshLodGroup crowd(allocator);
        crowd.lodCount = CrowdLods;
        return Add(profile, "SmallProp", Move(small)) && Add(profile, "Crowd", Move(crowd))
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    void Ask(const Text& text, MeshDetailsLayout::ConfirmReply&& reply) noexcept {
        ++asked;
        shown = text.Clone();
        pending = Move(reply);
    }

    void Answer(bool accepted) noexcept {
        MeshDetailsLayout::ConfirmReply call = Move(pending);
        pending = {};
        call.ExecuteIfBound(accepted);
    }

    SharedPtr<MeshDetailsLayout> layout;
    MeshDetailsLayout::ConfirmReply pending{};
    // 마지막으로 물은 글이다.
    Text shown;
    uint32 asked = 0;
    // 프로파일을 읽은 수와, 읽기가 실패할지다.
    uint32 reads = 0;
    bool fails = false;
};

} // namespace mesh_details_test
