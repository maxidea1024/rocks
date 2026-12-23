#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

class NuggetKeyWriter;

} // namespace rocks

namespace rocks::bake_surface {

struct BakeSurfacePlan;

} // namespace rocks::bake_surface

namespace rocks::bake_texture {

struct BakeTextureSource;

} // namespace rocks::bake_texture

namespace rocks::bake_extract {

struct ExtractState;
struct InstanceSurfaceInput;
struct MaterialRecord;

// 표면 너겟 키다(Docs/Design/Ignis 14.9.5절 "캐시"·14.9.9절 IG4a5d). 채널 값에 닿는 입력을 모두
// 담는다. two-sided와 clip은 채널 값을 바꾸지 않아 넣지 않는다. 조합·텍스처·메시 부분은 한 번만
// 계산해 나눠 쓴다. 레벨 지문(14.9.10절)도 조합·메시 부분을 쓴다.
//
// 사용 예:
//   SurfaceKeys keys(state);
//   if (auto ready = keys.Initialize(); !ready) { return ready; }
//   auto key = keys.MaterialKey(combo, plan);          // 재질 공간
//   auto other = keys.InstanceKey(combo, plan, input); // 인스턴스 공간
//
// 스레드: 게임 스레드에서 부른다(텍스처 설정을 반영 정보로 쓴다).
class SurfaceKeys {
public:
    explicit SurfaceKeys(ExtractState& state) noexcept;

    // 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    // combo는 평가할 수 있는(값과 상수 블록이 있는) ExtractState::materials 번호다. 오류: 할당
    // 실패, 텍스처 설정의 반영 정보를 읽지 못함.
    Result<ContentHash> MaterialKey(uint32 combo,
                                    const bake_surface::BakeSurfacePlan& plan) noexcept;
    Result<ContentHash> InstanceKey(uint32 combo, const bake_surface::BakeSurfacePlan& plan,
                                    const InstanceSurfaceInput& input) noexcept;

    // 레벨 지문에 드는 조합의 요약이다(14.9.10절 "머티리얼 요약"): 조합 부분에 plan이 따로 읽는
    // two-sided·clip 등을 더한다. Volume 도메인이면 조합 부분 대신 표지를 쓴다.
    Result<ContentHash> MaterialDigest(uint32 combo,
                                       const bake_surface::BakeSurfacePlan& plan) noexcept;

    // 하늘에 넣는 구름 머티리얼(ExtractState::cloudMaterial)의 요약이다. 상수 블록까지 평가한
    // 것이어야 한다.
    Result<ContentHash> CloudDigest() noexcept;

    // 하늘에 찍는 sky 재질(ExtractState::skyMaterials의 number 번)의 요약이다. 조건은 같다.
    Result<ContentHash> SkyDigest(uint32 number) noexcept;

    // ExtractState::meshes의 mesh 번 LOD의 빌드 자료 해시다(Initialize 없이도 부른다).
    Result<ContentHash> MeshDigest(uint32 mesh, uint32 lod) noexcept;

private:
    Result<ContentHash> ComboDigest(uint32 combo) noexcept;
    Result<ContentHash> RecordDigest(const MaterialRecord& record) noexcept;
    Result<ContentHash> TextureDigest(uint32 source) noexcept;
    Result<void> WriteTextures(NuggetKeyWriter& writer, const MaterialRecord& record) noexcept;
    Result<void> WriteTextureBuild(NuggetKeyWriter& writer,
                                   const bake_texture::BakeTextureSource& source) noexcept;
    Result<void> WriteHead(NuggetKeyWriter& writer, uint32 combo,
                           const bake_surface::BakeSurfacePlan& plan) noexcept;

    ExtractState& state_;
    // ExtractState::materials·materialTextures 번호마다의 해시다(아직 계산하지 않았으면 빈다).
    Array<Optional<ContentHash>> combos_;
    Array<Optional<ContentHash>> textures_;
    // (메시 번호 << 32 | LOD)마다의 빌드 자료 해시다.
    HashMap<uint64, ContentHash> meshes_;
};

} // namespace rocks::bake_extract
