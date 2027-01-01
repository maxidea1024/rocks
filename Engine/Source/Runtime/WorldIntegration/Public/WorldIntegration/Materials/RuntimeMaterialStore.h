#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Materials/RuntimeMaterialValue.h>
#include <WorldIntegration/Materials/SlotHandleHash.h>

namespace rocks {

class RuntimeRenderTargetStore;

// World 하나의 런타임 머티리얼 값이다(Docs/Design/Terrain 14.4.1절 TNR1c1 — UE
// UMaterialInstanceDynamic의 값 테이블). 부모 에셋, 사용자 수와 바꾼 값만 갖고 렌더를 모른다. 렌더
// 연결이 없거나(전용 서버) 늦게 붙거나 다시 붙어도 값이 남는다. 렌더 쪽 사본은 연결의
// RuntimeMaterialRenderCache가 만든다.
//
// - 부모는 만들 때 정하고 바꾸지 않는다(UE와 같다). 다른 부모가 필요하면 새로 만들어 CopyValues로
//   값을 옮긴다.
// - 여기서는 파라미터가 있는지, 종류가 맞는지 모른다(부모를 읽기 전일 수 있다). 그 확인은 렌더 쪽
//   사본이 한다(RuntimeMaterialRenderCache::Check).
// - 실행 중 render target을 가리키는 값은 그 저장소의 사용자 하나다(Docs/Design/
//   RenderTargetTexture 6장). 값이 바뀌거나 지워지면 놓는다.
//
// 사용 예(게임 lane):
//   auto id = scene.RuntimeMaterials().Create(rockMaterial);
//   (void)scene.RuntimeMaterials().SetScalar(id.Value(), names.TryIntern("Wetness").Value(), 0.5f);
//   connection.UseMaterial(id.Value());   // 장면이 그릴 때
//   (void)scene.RuntimeMaterials().Release(id.Value());
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RuntimeMaterialStore {
public:
    struct Record {
        explicit Record(Allocator& allocator) noexcept
            : values(allocator), fontPage(allocator), reported(allocator) {
            fontPage.type = material::MaterialParameterType::Texture;
            fontPage.optional = true;
        }

        AssetId parent;
        uint32 users = 1;
        // 값이 바뀔 때마다 오른다.
        uint64 version = 0;
        // 텍스처 값이 바뀌거나 지워질 때 오른다.
        uint64 textureVersion = 0;
        uint32 nextSerial = 1;
        // 적은 순서다(마지막에 바꾼 값이 뒤). 이름과 키가 같은 파라미터를 가리키면 뒤의 값이
        // 이긴다.
        Array<RuntimeMaterialValue> values;
        // 모든 글꼴 파라미터에 넣는 페이지다(SetFontPage). 이름과 키는 쓰지 않는다. hasFontPage가
        // 거짓이면 넣지 않는다.
        RuntimeMaterialValue fontPage;
        bool hasFontPage = false;
        // 값을 담아 온 원본이다(CaptureValues). 담아 온 적이 없으면 null이다.
        RuntimeMaterialId source;
        // 이미 알린 문제다(NoteReported). 값이 아니라 로그의 기억이라 읽는 쪽도 적는다.
        mutable Array<uint64> reported;
    };

    // renderTargets는 SetTexture가 받을 실행 중 render target의 저장소다(null이면 받지 않는다). 이
    // 객체보다 오래 산다.
    explicit RuntimeMaterialStore(Allocator& allocator,
                                  RuntimeRenderTargetStore* renderTargets = nullptr) noexcept;
    // 남은 값이 가리키는 render target의 사용자를 놓는다.
    ~RuntimeMaterialStore() noexcept;

    RuntimeMaterialStore(const RuntimeMaterialStore&) = delete;
    RuntimeMaterialStore& operator=(const RuntimeMaterialStore&) = delete;

    // 이 저장소의 번호다(RuntimeMaterialId::store).
    uint32 StoreId() const noexcept {
        return storeId_;
    }

    // parent(Material·MaterialInstance 에셋)의 런타임 머티리얼을 만든다. 만든 쪽이 사용자 하나다.
    // 오류: null parent InvalidArgument, 할당 실패.
    Result<RuntimeMaterialId> Create(AssetId parent) noexcept;
    // 사용자를 하나 더하거나 뺀다. 0이 되면 값을 지운다(그리는 중인 렌더 쪽 사본은 장면이 놓을
    // 때까지 마지막 값으로 남는다). 오류: 모르는 번호 NotFound.
    Result<void> AddUser(RuntimeMaterialId id) noexcept;
    Result<void> Release(RuntimeMaterialId id) noexcept;

    // 값을 적는다. 비트까지 같은 값이면 version이 오르지 않는다. optional이면 부모에 그 파라미터가
    // 없어도 알리지 않는다(RuntimeMaterialValue::optional). 오류(값은 그대로다): 모르는 번호나
    // 모르는 render target NotFound, 빈 이름 InvalidArgument, 할당 실패.
    Result<void> SetScalar(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                           float value, bool optional = false) noexcept;
    Result<void> SetVector(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                           const LinearColor& value, bool optional = false) noexcept;
    Result<void> SetDoubleVector(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                                 const double (&value)[material::MaterialParameterComponents],
                                 bool optional = false) noexcept;
    Result<void> SetBool(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                         bool value, bool optional = false) noexcept;
    Result<void> SetTexture(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                            const RuntimeMaterialTexture& value, bool optional = false) noexcept;
    // 런타임 가상 텍스처 에셋이다(null이면 비어 있는 것으로 읽는다). 저장소는 번호만 갖고 에셋을
    // 읽지 않으므로 내용의 종류를 모른다. 종류가 부모의 것과 다르면 그릴 때 비어 있는 것으로 읽고
    // Warning을 남긴다.
    Result<void> SetVirtualTexture(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                                   AssetId value, bool optional = false) noexcept;
    // 부모의 모든 글꼴 파라미터(MaterialParameterInfo::isFont)에 page를 넣는다(Docs/Design/Font
    // 18.5절 — UE가 글자를 그릴 때 하는 일). 파라미터의 이름을 몰라도 되고 부모를 읽기 전에도 된다.
    // 한 파라미터를 이름이나 키로 짚어 넣은 텍스처가 있으면 그쪽이 이긴다. 글꼴 파라미터가 없는
    // 머티리얼이면 아무 일도 없다. page가 없음(null)이면 렌더러의 기본 텍스처다. 오류: SetTexture와
    // 같다.
    Result<void> SetFontPage(RuntimeMaterialId id, const RuntimeMaterialTexture& page) noexcept;
    // 넣은 페이지를 지운다(없으면 무동작). 오류: 모르는 번호 NotFound.
    Result<void> ClearFontPage(RuntimeMaterialId id) noexcept;
    // 바꾼 값을 지워 부모 값으로 되돌린다(바꾼 적이 없으면 무동작). 이름으로 적은 값은 이름으로,
    // 키로 적은 값은 키로 지운다. 오류: 모르는 번호 NotFound.
    Result<void> Clear(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter) noexcept;
    // 바꾼 값과 글꼴 페이지를 모두 지운다.
    Result<void> ClearAll(RuntimeMaterialId id) noexcept;
    // 글꼴 페이지까지 포함해 to의 값을 from의 값으로 바꾼다(UE CopyParameterOverrides). 오류:
    // 모르는 번호 NotFound, 할당 실패(to는 그대로다).
    Result<void> CopyValues(RuntimeMaterialId from, RuntimeMaterialId to) noexcept;
    // CopyValues와 같지만 to가 from의 지금 값을 잠시 대신하는 사본이다(render target에 그리는
    // 순간의 값 — Docs/Design/RenderTargetTexture 7.4절). 값의 번호를 그대로 옮기고 원본을 적어
    // 둔다. 같은 문제는 사본이 몇이든 원본의 것으로 한 번만 알린다(NoteReported). 오류:
    // CopyValues와 같다.
    Result<void> CaptureValues(RuntimeMaterialId from, RuntimeMaterialId to) noexcept;
    // problem을 처음 알리는 것이면 적어 두고 참을 준다. 사본이면 원본의 기록에 적는다(원본이
    // 없어졌으면 사본의 기록). 기억하지 못하면 되풀이해 알릴 뿐이다. 모르는 번호면 참이다.
    bool NoteReported(RuntimeMaterialId id, uint64 problem) const noexcept;
    // 삽입 텍스처를 가리키는 값을 모두 지운다(부모 텍스처로 돌아간다). 렌더 연결이 떨어져 삽입
    // 텍스처가 사라졌을 때 부른다.
    void DropLaneTextures() noexcept;
    // texture를 가리키는 값이 있는가다. 삽입 텍스처를 회수하기 전에 묻는다.
    bool UsesLaneTexture(render::RenderHandle texture) const noexcept {
        return !texture.IsNull() && laneUses_.Find(texture.slot) != nullptr;
    }

    // id의 기록이다(모르는 번호면 null). 다음 Create·Release까지 유효하다.
    const Record* Find(RuntimeMaterialId id) const noexcept;
    // parameter에 바꾼 값이다(없으면 null). 수명은 Find와 같고, 그 머티리얼 값을 바꾸면 끝난다.
    const RuntimeMaterialValue* FindValue(RuntimeMaterialId id,
                                          const RuntimeMaterialParameter& parameter) const noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(records_.Size());
    }

private:
    Record* FindRecord(RuntimeMaterialId id) noexcept;
    // target의 값을 source의 값으로 바꾼다. keepsSerials면 값의 번호도 옮긴다.
    Result<void> ReplaceValues(const Record& source, Record& target, bool keepsSerials) noexcept;
    // 값 하나가 삽입 텍스처나 render target을 가리키기 시작하거나 그만둔다(에셋이면 무동작). 오류:
    // 할당 실패, 모르는 render target NotFound.
    Result<void> AddTextureUse(const RuntimeMaterialTexture& texture) noexcept;
    void DropTextureUse(const RuntimeMaterialTexture& texture) noexcept;
    void DropTextureUses(const Array<RuntimeMaterialValue>& values) noexcept;
    // record의 글꼴 페이지를 비우고 그 텍스처의 사용을 놓는다(판은 올리지 않는다).
    void DropFontPage(Record& record) noexcept;
    Result<void> Store(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                       material::MaterialParameterType type, const double* numbers,
                       usize components, const RuntimeMaterialTexture& texture,
                       bool optional) noexcept;

    Allocator& allocator_;
    RuntimeRenderTargetStore* renderTargets_ = nullptr;
    uint32 storeId_ = 0;
    SlotArray<Record> records_;
    // 삽입 텍스처마다 그것을 가리키는 값의 수다.
    HashMap<SlotHandle, uint32, SlotHandleHash> laneUses_;
};

} // namespace rocks
