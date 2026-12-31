#pragma once

#include "../../Validity/AssetContentStamp.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Ignis/BakeLightmapMesh.h>

namespace rocks {

class LevelLightingRegistry;
struct TargetProfile;

namespace bake_extract {

class BakeAssetStamps;

} // namespace bake_extract

} // namespace rocks

namespace rocks::bake_session {

// 굽는 동안 라이트맵 UV가 바뀐 메시를 찾아 미리보기에 알린다(Docs/Design/Ignis 14.20.9절 IG-V6c
// "빼는 항목"). 그 메시를 쓰는 물체에는 구운 빛의 자리가 맞지 않는다. 메시의 판이 달라졌을 때만
// 열어 보고, UV를 정하는 값의 키를 구운 때의 것과 견준다. 되돌리면 다시 쓰게 한다.
//
// 장면을 다시 추출하기를 기다리지 않으므로 끌기 중이나 고친 장면을 구울 수 없는 동안에도 맞다.
//
// 스레드: 게임 스레드에서만 부른다.
//
// 예:
//   watch.Add(serial, extracted.lightmapMeshes.View(), packages, &cache->stamps);
//   ... 프레임마다: watch.Update(packages, profile, registry, 256);
class ROCKS_IGNIS_API BakedMeshWatch {
public:
    // 잠깐 읽을 수 없던 메시를 다시 읽기까지의 Update 횟수다.
    static constexpr uint32 RetryUpdates = 30;

    BakedMeshWatch() noexcept;
    BakedMeshWatch(const BakedMeshWatch&) = delete;
    BakedMeshWatch& operator=(const BakedMeshWatch&) = delete;

    // serial의 미리보기를 meshes로 구웠다(에셋 id 순). 같은 serial을 다시 더하면 목록을 바꾼다.
    // stamps는 그 장면의 추출이 읽은 판이다. null이면 방금 게임 스레드에서 추출한 것으로 보고
    // 지금의 판을 쓴다. 오류: 할당 실패(지켜보던 것은 그대로다).
    Result<void> Add(uint64 serial, Span<const BakeLightmapMesh> meshes,
                     const EditorPackageSet& packages,
                     const bake_extract::BakeAssetStamps* stamps) noexcept;

    // 메시를 limit개까지 견주고, 판이 달라진 것을 하나까지 연다. 그런 뒤 registry의 미리보기마다
    // UV가 바뀐 메시의 목록을 알린다. 없어진 미리보기는 잊는다. 메시를 열었으면 걸린 시간(ns)을,
    // 아니면 0을 돌려준다.
    //
    // 읽을 수 없는 메시는 바뀐 것으로 본다. 잠깐 읽을 수 없으면(다른 프로그램이 파일을 쥠 등) 앞선
    // 답을 두고 나중에 다시 읽는다.
    uint64 Update(EditorPackageSet& packages, const TargetProfile& profile,
                  LevelLightingRegistry& registry, usize limit) noexcept;

private:
    struct Mesh {
        AssetId asset;
        // 지금의 키다. isReadable일 때만 있다.
        ContentHash uvKey;
        bool isReadable = true;
        // 거짓이면 stamp와 관계없이 읽어 본다.
        bool hasStamp = false;
        bake_validity::AssetContentStamp stamp;
        // 이 번째 Update부터 다시 읽는다.
        uint64 retryAt = 0;
    };

    struct Preview {
        explicit Preview(Allocator& allocator) noexcept : baked(allocator) {
        }

        uint64 serial = 0;
        // 구운 때의 메시와 키다.
        Array<BakeLightmapMesh> baked;
        // 목록을 다시 알려야 한다.
        bool isOutdated = true;
    };

    const Mesh* FindMesh(AssetId asset) const noexcept;
    // 없어진 미리보기와 아무도 쓰지 않는 메시를 잊는다.
    void Forget(LevelLightingRegistry& registry) noexcept;
    // 판이 달라진 메시를 읽는다. 열었으면 참이다.
    bool Check(EditorPackageSet& packages, const TargetProfile& profile, Mesh& mesh) noexcept;
    Result<void> Tell(LevelLightingRegistry& registry, Preview& preview) const noexcept;

    // 에셋 id 순이다.
    Array<Mesh> meshes_;
    Array<Preview> previews_;
    // 다음에 견줄 자리다.
    usize next_ = 0;
    uint64 updates_ = 0;
};

} // namespace rocks::bake_session
