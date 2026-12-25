#include "stdafx.h"
#include "dx10SamplerStateCache.h"

#include "../dx10StateUtils.h"

using dx10StateUtils::operator==;

dx10SamplerStateCache SSManager;

static bool is_aniso_filter(D3D_FILTER filter)
{
	return filter == D3D_FILTER_ANISOTROPIC || filter == D3D_FILTER_COMPARISON_ANISOTROPIC;
}

dx10SamplerStateCache::dx10SamplerStateCache():
	m_bAnisoActive(false), m_uiConfiguredAniso(1), m_uiMipLODBias(0.0f)
{
	static const int iMaxRSStates = 16;
	m_StateArray.reserve(iMaxRSStates);
	ResetDeviceState();
}

dx10SamplerStateCache::~dx10SamplerStateCache()
{
	ClearStateArray();
}

void dx10SamplerStateCache::BuildPairLocked(StateRecord& rec)
{
	StateDecs noAnisoDesc = rec.m_baseDesc;
	noAnisoDesc.MaxAnisotropy = 1;
	noAnisoDesc.MipLODBias = m_uiMipLODBias;
	dx10StateUtils::ValidateState(noAnisoDesc);

	IDeviceState* newNoAniso = nullptr;
	CreateState(noAnisoDesc, &newNoAniso);

	IDeviceState* newAniso = nullptr;
	const u32 aniso = m_uiConfiguredAniso.load(std::memory_order_relaxed);
	if (aniso > 1 && is_aniso_filter(rec.m_baseDesc.Filter))
	{
		StateDecs anisoDesc = rec.m_baseDesc;
		anisoDesc.MaxAnisotropy = aniso;
		anisoDesc.MipLODBias = m_uiMipLODBias;
		dx10StateUtils::ValidateState(anisoDesc);
		CreateState(anisoDesc, &newAniso);
	}
	else
	{
		newAniso = newNoAniso;
		if (newAniso)
			newAniso->AddRef();
	}

	if (rec.m_pStateNoAniso)
		m_RetiredStates.push_back(rec.m_pStateNoAniso);
	if (rec.m_pStateAniso)
		m_RetiredStates.push_back(rec.m_pStateAniso);

	rec.m_pStateNoAniso = newNoAniso;
	rec.m_pStateAniso = newAniso;
}

dx10SamplerStateCache::SHandle dx10SamplerStateCache::GetState(D3D_SAMPLER_DESC& desc)
{
	StateDecs baseDesc = desc;
	baseDesc.MaxAnisotropy = 1;
	baseDesc.MipLODBias = 0.0f;
	dx10StateUtils::ValidateState(baseDesc);

	const u32 crc = dx10StateUtils::GetHash(baseDesc);

#ifdef USE_DX11
	{
		xrSRWLockGuard read(m_state_lock, true);
		const SHandle existing = FindStateLocked(baseDesc, crc);
		if (existing != hInvalidHandle)
			return existing;
	}
	xrSRWLockGuard write(m_state_lock);
#endif

	SHandle hResult = FindStateLocked(baseDesc, crc);

	if (hResult == hInvalidHandle)
	{
		StateRecord rec = {};
		rec.m_crc = crc;
		rec.m_baseDesc = baseDesc;
		BuildPairLocked(rec);
		hResult = m_StateArray.size();
		m_StateArray.push_back(rec);
	}

	return hResult;
}

void dx10SamplerStateCache::CreateState(StateDecs desc, IDeviceState** ppIState)
{
	CHK_DX(HW.pDevice->CreateSamplerState(&desc, ppIState));
}

dx10SamplerStateCache::SHandle dx10SamplerStateCache::FindStateLocked(const StateDecs& baseDesc, u32 StateCRC) const
{
	for (u32 i = 0; i < m_StateArray.size(); ++i)
	{
		if (m_StateArray[i].m_crc == StateCRC && m_StateArray[i].m_baseDesc == baseDesc)
			return i;
	}

	return (u32)hInvalidHandle;
}

void dx10SamplerStateCache::ClearStateArray()
{
#ifdef USE_DX11
	xrSRWLockGuard write(m_state_lock);
#endif
	for (u32 i = 0; i < m_StateArray.size(); ++i)
	{
		_RELEASE(m_StateArray[i].m_pStateNoAniso);
		_RELEASE(m_StateArray[i].m_pStateAniso);
	}
	m_StateArray.clear_not_free();

	for (u32 i = 0; i < m_RetiredStates.size(); ++i)
	{
		_RELEASE(m_RetiredStates[i]);
	}
	m_RetiredStates.clear();
}

void dx10SamplerStateCache::PrepareSamplerStates(
	HArray& samplers,
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
	SHandle pCurrentState[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT],
	u32& uiMin,
	u32& uiMax
) const
{
	ZeroMemory(pSS, sizeof(pSS[0]) * D3D_COMMONSHADER_SAMPLER_SLOT_COUNT);

#ifdef USE_DX11
	xrSRWLockGuard read(m_state_lock, true);
#endif
	const bool useAniso = m_bAnisoActive.load(std::memory_order_acquire);

	for (u32 i = 0; i < samplers.size(); ++i)
	{
		if (samplers[i] != hInvalidHandle)
		{
			VERIFY(samplers[i] < m_StateArray.size());
			const StateRecord& rec = m_StateArray[samplers[i]];
			pSS[i] = useAniso ? rec.m_pStateAniso : rec.m_pStateNoAniso;
		}
	}

	uiMin = 0;
	uiMax = D3D_COMMONSHADER_SAMPLER_SLOT_COUNT - 1;
}

void dx10SamplerStateCache::VSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aVSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->VSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::PSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aPSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->PSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::GSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aGSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->GSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

#ifdef USE_DX11
void dx10SamplerStateCache::HSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aHSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->HSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::DSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aDSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->DSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}

void dx10SamplerStateCache::CSApplySamplers(u32 context_id, HArray& samplers)
{
	ID3DSamplerState* pSS[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT];
	u32 uiMin;
	u32 uiMax;
	PrepareSamplerStates(samplers, pSS, m_aCSSamplers, uiMin, uiMax);
	HW.get_context(context_id)->CSSetSamplers(uiMin, uiMax - uiMin + 1, &pSS[uiMin]);
}
#endif


void dx10SamplerStateCache::SetMaxAnisotropy(u32 uiMaxAniso)
{
	clamp(uiMaxAniso, (u32)1, (u32)16);

	// Per-frame fast path (phase_scene_begin / disable_aniso): zero locks, zero D3D11 sampler churn
	if (uiMaxAniso == 1)
	{
		m_bAnisoActive.store(false, std::memory_order_release);
		return;
	}

	if (m_uiConfiguredAniso.load(std::memory_order_acquire) == uiMaxAniso)
	{
		m_bAnisoActive.store(true, std::memory_order_release);
		return;
	}

#ifdef USE_DX11
	xrSRWLockGuard write(m_state_lock);
#endif
	if (m_uiConfiguredAniso.load(std::memory_order_relaxed) != uiMaxAniso)
	{
		m_uiConfiguredAniso.store(uiMaxAniso, std::memory_order_relaxed);
		for (u32 i = 0; i < m_StateArray.size(); ++i)
		{
			StateRecord& rec = m_StateArray[i];
			if (!is_aniso_filter(rec.m_baseDesc.Filter))
				continue;

			StateDecs anisoDesc = rec.m_baseDesc;
			anisoDesc.MaxAnisotropy = uiMaxAniso;
			anisoDesc.MipLODBias = m_uiMipLODBias;
			dx10StateUtils::ValidateState(anisoDesc);

			IDeviceState* newAniso = nullptr;
			CreateState(anisoDesc, &newAniso);
			if (rec.m_pStateAniso)
				m_RetiredStates.push_back(rec.m_pStateAniso);
			rec.m_pStateAniso = newAniso;
		}
	}
	m_bAnisoActive.store(true, std::memory_order_release);
}

void dx10SamplerStateCache::SetMipLODBias(float uiMipLODBias)
{
	if (ps_ssfx_upscaler != Device.Upscalers::NONE)
	{
		if (ps_ssfx_upscaler_automipmap)
		{
			// Formula from the DLSS/FSR programming guide
			uiMipLODBias = log2(float(Device.Real_Width) / Device.Target_Width) - 1.0f;
			Msg("- UPSCALING : Auto Mip-Map Bias [ %f ]", uiMipLODBias);
		}
		else
			Msg("- UPSCALING : Auto Mip-Map disabled by command.");
	}

#ifdef USE_DX11
	xrSRWLockGuard write(m_state_lock);
#endif
	if (m_uiMipLODBias == uiMipLODBias)
		return;

	m_uiMipLODBias = uiMipLODBias;

	for (u32 i = 0; i < m_StateArray.size(); ++i)
	{
		BuildPairLocked(m_StateArray[i]);
	}
}


void dx10SamplerStateCache::ResetDeviceState()
{
	for (int i = 0; i < sizeof(m_aPSSamplers) / sizeof(m_aPSSamplers[0]); ++i)
	{
		m_aPSSamplers[i] = (SHandle)hInvalidHandle;
		m_aVSSamplers[i] = (SHandle)hInvalidHandle;
		m_aGSSamplers[i] = (SHandle)hInvalidHandle;
#ifdef USE_DX11
		m_aHSSamplers[i] = (SHandle)hInvalidHandle;
		m_aDSSamplers[i] = (SHandle)hInvalidHandle;
		m_aCSSamplers[i] = (SHandle)hInvalidHandle;
#endif
	}
}
