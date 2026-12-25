#ifndef	dx10SamplerStateCache_included
#define	dx10SamplerStateCache_included
#pragma once

#include <atomic>

class dx10SamplerStateCache
{
public:
	enum
	{
		hInvalidHandle = 0xFFFFFFFF
	};

	//	State handle
	typedef u32 SHandle;
	typedef xr_vector<SHandle> HArray;
public:
	dx10SamplerStateCache();
	~dx10SamplerStateCache();

	void ClearStateArray();

	SHandle GetState(D3D_SAMPLER_DESC& desc);

	void VSApplySamplers(u32 context_id, HArray& samplers);
	void PSApplySamplers(u32 context_id, HArray& samplers);
	void GSApplySamplers(u32 context_id, HArray& samplers);
#ifdef USE_DX11
	void HSApplySamplers(u32 context_id, HArray& samplers);
	void DSApplySamplers(u32 context_id, HArray& samplers);
	void CSApplySamplers(u32 context_id, HArray& samplers);
#endif

	void SetMaxAnisotropy(u32 uiMaxAniso);
	void SetMipLODBias(float uiMipLODBias);

	//	Marks all device sample as unused
	void ResetDeviceState();

	//	Private declarations
private:
	typedef ID3DSamplerState IDeviceState;
	typedef D3D_SAMPLER_DESC StateDecs;

	struct StateRecord
	{
		u32 m_crc;
		StateDecs m_baseDesc;
		IDeviceState* m_pStateNoAniso;
		IDeviceState* m_pStateAniso;
	};

private:
	void CreateState(StateDecs desc, IDeviceState** ppIState);
	void BuildPairLocked(StateRecord& rec);
	SHandle FindStateLocked(const StateDecs& baseDesc, u32 StateCRC) const;

	void PrepareSamplerStates(
		HArray& samplers,
		ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
		SHandle pCurrentState[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
		u32& uiMin,
		u32& uiMax
	) const;

	//	Private data
private:
#ifdef USE_DX11
	mutable xrSRWLock m_state_lock;
#endif
	//	This must be cleared on device destroy
	xr_vector<StateRecord> m_StateArray;
	//	Keep superseded COM states alive until device teardown so in-flight deferred contexts never see freed pointers
	xr_vector<IDeviceState*> m_RetiredStates;

	SHandle m_aPSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	SHandle m_aVSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	SHandle m_aGSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
#ifdef USE_DX11
	SHandle m_aHSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	SHandle m_aDSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	SHandle m_aCSSamplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
#endif

	std::atomic<bool> m_bAnisoActive;
	std::atomic<u32> m_uiConfiguredAniso;
	float m_uiMipLODBias;
};

extern dx10SamplerStateCache SSManager;

#endif	//	dx10SamplerStateCache_included
