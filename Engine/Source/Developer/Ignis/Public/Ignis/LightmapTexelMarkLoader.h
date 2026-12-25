#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSet.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Lightmap/LightingAtlasTextures.h>

namespace rocks {

class LevelLightingRegistry;
class World;

// 편집 World가 쓰는 구운 자료의 texel 상태를 모아 두는 객체다(Docs/Design/Ignis 14.19.6·14.19.7절 —
// 보기 모드 LightmapTexels). 등록부에 올라 있는 자료를 따라가며 Level마다 파일 하나를 한 번만
// 읽는다. 스트리밍 셀의 몫은 쿠킹한 자료라 건너뛴다.
//
// 사용 예(셸 — 모드를 쓰는 동안 프레임마다, 등록부의 UpdateValidity 뒤):
//   loader.Update(world, layout.IntermediateDirectory());
//   if (!loader.IsLoading() && loader.Revision() != seen) {
//       seen = loader.Revision();
//       loader.ForEachAtlas([](const LightingAtlasTextures& textures,
//                              const ignis::LightmapTexelMarkAtlas& atlas) noexcept { ... });
//   }
//
// 모드를 그만 쓰거나 World를 바꾸면 Clear를 부른다. 게임 스레드 전용이다.
class ROCKS_IGNIS_API LightmapTexelMarkLoader {
public:
    LightmapTexelMarkLoader() noexcept;

    LightmapTexelMarkLoader(const LightmapTexelMarkLoader&) = delete;
    LightmapTexelMarkLoader& operator=(const LightmapTexelMarkLoader&) = delete;

    // 등록부가 달라졌으면 목록을 맞추고, 읽지 않은 파일이 있으면 하나 읽는다.
    // intermediateDirectory는 ProjectLayout::IntermediateDirectory다. 파일이 없는 것은 알리지 않고
    // (구운 컴퓨터에만 있다), 읽지 못한 것은 Warning을 한 번 남긴다. 자료를 다시 올리기 전에는 다시
    // 읽지 않는다.
    void Update(World& world, StringView intermediateDirectory) noexcept;

    // 모두 놓는다. 다음 Update가 처음부터 읽는다.
    void Clear() noexcept;

    // 읽을 파일이 남았는지다.
    bool IsLoading() const noexcept;
    // 상태를 읽지 못한 자료가 있는지다. 그 자료의 물체는 "모름"으로 보인다.
    bool IsMissing() const noexcept;

    // 가진 상태가 달라질 때마다 커지는 번호다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 읽은 atlas마다 visitor(const LightingAtlasTextures&, const ignis::LightmapTexelMarkAtlas&)를
    // 부른다. 받은 것은 다음 Update나 Clear까지 산다.
    template <class Visitor>
    void ForEachAtlas(Visitor&& visitor) const noexcept {
        for (const Data& data : data_) {
            for (usize index = 0; index < data.marks.atlases.Size(); ++index) {
                visitor(data.textures[index], data.marks.atlases[index]);
            }
        }
    }

    // 구웠지만 atlas에 자리가 없는 컴포넌트의 상태다(FindBakedObjectTexelMark). 없으면 Outside다.
    ignis::LightmapTexelMark FindObjectMark(World& world, ObjectHandle component) const noexcept;

private:
    enum class State : uint8 {
        Unread,
        Loaded,
        // 파일이 없거나 읽지 못했다.
        Missing,
    };

    // 등록부에 올라 있는 자료 하나다. 같은 장면을 다시 구우면 checksum은 같고 텍스처만 새것이므로
    // 올릴 때마다 새로 나오는 등록 번호로 가린다.
    struct Data {
        Data(ObjectHandle level, uint64 serial) noexcept;

        ObjectHandle level;
        uint64 serial = 0;
        State state = State::Unread;
        // marks.atlases와 같은 순서다.
        Array<LightingAtlasTextures> textures;
        ignis::LightmapTexelMarkSet marks;
    };

    // 등록부의 목록에 맞춘다. 남은 자료의 상태는 그대로 옮긴다.
    Result<void> Follow(const LevelLightingRegistry& registry) noexcept;
    static Result<void> Read(World& world, const LevelLightingRegistry& registry,
                             StringView intermediateDirectory, Data& data) noexcept;

    Array<Data> data_;
    uint64 revision_ = 0;
    // 마지막으로 맞춘 등록부의 번호다.
    uint64 registryRevision_ = 0;
    bool hasFollowed_ = false;
};

} // namespace rocks
