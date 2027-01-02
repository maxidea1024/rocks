#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodAssetHashes.h>
#include <HlodBuild/HlodMeshReader.h>
#include <HlodBuild/HlodPreparedStandIn.h>
#include <HlodBuild/HlodStandInFailure.h>
#include <HlodBuildInterface/HlodOutputComponent.h>
#include <HlodBuildInterface/HlodSource.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;
class HlodBuilderTable;
class HlodLayerAsset;
struct TargetProfile;

namespace platform {

class FileSystem;

} // namespace platform

// 대신(HlodActor)을 하나씩 굽는다(Docs/Design/Hlod 3.5·4.1절). Prepare가 key까지 만들고, key가 앞
// 결과와 다를 때만 Bake를 부른다. 읽은 메시의 값과 에셋의 해시는 간직하므로 굽기 한 번에 하나를
// 쓴다.
//
// 사용 예:
//   HlodStandInBaker baker(allocator, packages, files, index, builders, profile);
//   if (auto begun = baker.Begin(); !begun) { return begun; }
//   HlodPreparedStandIn prepared(allocator);
//   auto ready = baker.Prepare(layer, sources, {}, distance, bounds, prepared, failure);
//   if (ready && ready.Value() && !(prepared.key == record.key)) {
//       auto baked = baker.Bake(prepared, components, failure);
//   }
//
// Prepare와 Bake의 결과가 거짓이면 이 대신만 굽지 못한 것이고 까닭은 failure에 있다. 오류는 할당
// 실패뿐이다.
//
// 스레드: 패키지 집합의 게임 스레드 전용이다.
class ROCKS_HLODBUILD_API HlodStandInBaker final {
public:
    // 가리키는 것은 모두 이 객체보다 오래 산다. profile은 굽는 호스트의 것이다.
    HlodStandInBaker(Allocator& allocator, EditorPackageSet& packages, platform::FileSystem& files,
                     AssetIndex& index, const HlodBuilderTable& builders,
                     const TargetProfile& profile) noexcept;

    HlodStandInBaker(const HlodStandInBaker&) = delete;
    HlodStandInBaker& operator=(const HlodStandInBaker&) = delete;

    // 프로필의 해시를 만든다. 먼저 한 번 부른다. 오류: HashHlodProfile과 같다.
    Result<void> Begin() noexcept;

    // sources를 layer로 구울 준비를 한다. sources의 값은 out으로 옮겨 간다. contents는 소스가 된 앞
    // 단계 대신마다의 HashHlodActor(entity 순)이고 0단계면 비어 있다. visibleDistance는
    // 대신이 보이기 시작하는 거리(cm), bounds는 소스 전체의 월드 상자(cm)다. World 객체를 빌리지
    // 않은 자리에서 부른다.
    Result<bool> Prepare(AssetId layer, Array<HlodSource>& sources,
                         Span<const ContentHash> contents, double visibleDistance,
                         const Box<double>& bounds, HlodPreparedStandIn& out,
                         HlodStandInFailure& failure) noexcept;

    // 준비한 것을 구워 HlodActor에 만들 Component를 out 뒤에 더한다. 실패하면 out은 그대로다.
    Result<bool> Bake(HlodPreparedStandIn& prepared, Array<HlodOutputComponent>& out,
                      HlodStandInFailure& failure) noexcept;

    // 읽어 둔 에셋의 해시다. 대신의 content(HashHlodActor)도 이것으로 구해 두 번 읽지 않는다.
    HlodAssetHashes& Hashes() noexcept {
        return hashes_;
    }

private:
    Result<bool> OpenLayer(AssetId layer, Array<HlodSource>& sources, HlodPreparedStandIn& out,
                           HlodStandInFailure& failure) noexcept;
    Result<bool> ReadLayer(const HlodLayerAsset& layer, Array<HlodSource>& sources,
                           HlodPreparedStandIn& out, HlodStandInFailure& failure) noexcept;
    Result<bool> ReadMeshes(HlodPreparedPart& part, HlodStandInFailure& failure) noexcept;
    Result<bool> ReadScreenSizes(HlodPreparedPart& part, HlodStandInFailure& failure) noexcept;
    Result<bool> CheckUnchanged(const HlodPreparedPart& part, HlodStandInFailure& failure) noexcept;
    Result<void> MakeKey(Span<const ContentHash> contents, HlodPreparedStandIn& out) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    const HlodBuilderTable& builders_;
    const TargetProfile& profile_;
    HlodMeshReader meshes_;
    HlodAssetHashes hashes_;
    ContentHash profileHash_;
};

} // namespace rocks
