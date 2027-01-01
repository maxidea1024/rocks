#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialArtifactLinks.h>
#include <MaterialCook/MaterialTranslationLinkInputs.h>
#include <MaterialCook/MaterialTranslationLinkSource.h>
#include <MaterialSchema/MaterialParameterInfo.h>

namespace rocks {

class NamePool;

namespace detail {

class ParameterTable;

} // namespace detail

// 번역의 파라미터 표와 표 번호 연결을 만든다(Docs/Design/MaterialSystem 12.8절 MS3d3 7–8단계,
// Docs/Design/Ignis 결정 IGD55). 번역은 파라미터 기본값과 에셋 필드 번호를 담지 않으므로, 출처마다
// 소유 그래프의 파라미터 노드를 읽어 표(Material::parameters와 같은 내용)를 만들고 번역의
// 파라미터·텍스처(SVT 포함)·컬렉션·profile·물리 재질 번호를 표와 참조 번호 공간에 잇는다. 머티리얼
// 쿠킹 처리기와, 쿠킹 표가 없는 에디터 패키지를 읽는 조명 굽기가 함께 쓴다.
//
// 사용 예:
//   MaterialTranslationLinker linker(allocator, inputs);
//   // 같은 표를 쓰는 번역마다(쿠킹은 형식·품질 대상마다, 굽기는 하나)
//   if (auto added = linker.AddOrigins(source.origins); !added) { ... }
//   Array<material::MaterialParameterInfo> parameters(allocator);
//   auto conflict = linker.Finish(names, parameters);
//   if (!conflict || conflict.Value()) { ... 읽기 실패 또는 값 충돌 ... }
//   auto links = linker.Link(source);           // 다음 Link까지 유효
//   const uint32 row = links.Value().parameters[irParameter];
//
// 스레드: 입력 자료의 스레드(Registry 소유 스레드) 전용이다.
class ROCKS_MATERIALCOOK_API MaterialTranslationLinker {
public:
    MaterialTranslationLinker(Allocator& allocator,
                              const MaterialTranslationLinkInputs& inputs) noexcept;
    ~MaterialTranslationLinker();

    MaterialTranslationLinker(const MaterialTranslationLinker&) = delete;
    MaterialTranslationLinker& operator=(const MaterialTranslationLinker&) = delete;

    // 번역 하나의 출처를 표에 더한다. 같은 키의 값이 다르면 충돌로 기억하고(원인 Log Error) 성공을
    // 돌려준다(Finish가 알린다 — 모든 충돌을 Log에 남긴다).
    // 오류: 입력이 비었거나, 소유 그래프·파라미터 노드가 없거나 읽지 못함 InvalidArgument(원인 Log
    // Error), 할당 실패.
    Result<void> AddOrigins(Span<const material::IrParameterOrigin> origins) noexcept;

    // custom primitive data 파라미터를 더하고 표를 parameters에 쓴다(CompareParameterKeys 순·유일,
    // 기본 텍스처는 참조 번호 공간의 번호). 지금까지 값 충돌이 하나라도 있으면 true이고 표를 쓰지
    // 않는다. 오류: AddOrigins와 같다, 기본 텍스처가 참조에 없음 InvalidArgument(Log Error).
    Result<bool> Finish(NamePool& names,
                        Array<material::MaterialParameterInfo>& parameters) noexcept;

    // 번역 하나의 연결이다(Finish가 false를 돌려준 뒤에 부른다). 배열은 이 객체가 쥐고 다음
    // Link까지 유효하다.
    // 오류: 표나 참조 번호 공간에서 찾지 못한 파라미터·텍스처·컬렉션·profile·물리 재질이 있거나
    // Finish 전이면 InvalidArgument(원인 Log Error), 할당 실패.
    Result<MaterialArtifactLinks> Link(const MaterialTranslationLinkSource& source) noexcept;

private:
    Result<void> EnsureTable() noexcept;
    Result<void> LinkParameters(const MaterialTranslationLinkSource& source) noexcept;
    Result<void> LinkTextures(const MaterialTranslationLinkSource& source) noexcept;
    Result<void> LinkCollections(const MaterialTranslationLinkSource& source) noexcept;
    Result<void> LinkProfiles(const MaterialTranslationLinkSource& source) noexcept;
    // profile이 노드마다 따로인 두 종류(toon·specular)다. null은 기본 행 표지가 된다.
    Result<void> LinkToonProfiles(const MaterialTranslationLinkSource& source) noexcept;
    Result<void> LinkSpecularProfiles(const MaterialTranslationLinkSource& source) noexcept;
    Result<void> LinkPhysicalMaterials(const MaterialTranslationLinkSource& source) noexcept;
    // 출처 identity의 표 번호다(없으면 NoMaterialReference).
    uint32 ParameterIndex(const MaterialTranslationLinkSource& source,
                          Guid identity) const noexcept;

    Allocator* allocator_;
    MaterialTranslationLinkInputs inputs_;
    UniquePtr<detail::ParameterTable> table_;
    bool conflict_ = false;
    bool finished_ = false;
    Array<uint32> parameterLinks_;
    Array<uint32> textureLinks_;
    Array<uint32> textureParameterLinks_;
    Array<uint32> collectionLinks_;
    Array<ContentHash> collectionLayouts_;
    Array<uint32> profileLinks_;
    Array<uint32> toonProfileLinks_;
    Array<uint32> specularProfileLinks_;
    Array<uint32> physicalMaterialLinks_;
};

} // namespace rocks
